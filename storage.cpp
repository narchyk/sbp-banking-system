#include "storage.h"
#include "util.h"
#include <algorithm>
#include <sstream>

namespace sbp::storage {
    using namespace sbp::model;

    namespace {
        constexpr char kAccMagic[4] = { 'S', 'B', 'P', 'A' };
        constexpr char kTxMagic[4] = { 'S', 'B', 'P', 'T' };
        constexpr std::uint32_t kVersion = 1;

        // Считывает сущность из текстовой строки через перегруженный operator>>.
        template <class E>
        std::shared_ptr<E> parseWithStream(const std::string& line) {
            auto e = std::make_shared<E>();
            std::istringstream iss(line);
            iss >> *e;
            if (!iss) throw exc::DataError("Не удалось прочитать запись");
            return e;
        }
    } // namespace

    // Инициализирует репозитории ключами и настройками по умолчанию.
    Database::Database(const fs::path& dataDir, const fs::path& backupDir)
        : banks([](const Bank& b) { return b.id(); }, "Банк"),
        clients([](const Client& c) { return c.id(); }, "Клиент"),
        accounts([](const Account& a) { return a.number(); }, "Счёт"),
        bindings([](const PhoneBinding& b) { return b.phone(); }, "Привязка"),
        users([](const User& u) { return u.login(); }, "Пользователь"),
        settings(Settings::defaults()),
        dataDir_(dataDir),
        backupDir_(backupDir) {
    }

    // Очищает все коллекции в памяти и сбрасывает генератор ID.
    void Database::clearAll() {
        banks.clear();
        clients.clear();
        accounts.clear();
        bindings.clear();
        users.clear();
        journal.clear();
        index_.clear();
        settings = Settings::defaults();
        Entity::resetIds();
    }

    // Загружает все таблицы, настройки, журнал и проверяет целостность связей.
    void Database::load() {
        clearAll();
        loadSettings();
        banks.loadText(path("banks.txt"), "banks", [](const std::string& l) { return parseWithStream<Bank>(l); });
        clients.loadText(path("clients.txt"), "clients", [](const std::string& l) { return parseWithStream<Client>(l); });
        loadAccounts();
        bindings.loadText(path("bindings.txt"), "bindings",
            [](const std::string& l) { return parseWithStream<PhoneBinding>(l); });
        users.loadText(path("users.txt"), "users", [](const std::string& l) { return UserFactory::fromLine(l); });
        loadJournal();
        validateIntegrity();
    }

    // Загружает настройки системы из файла settings.txt.
    void Database::loadSettings() {
        const auto p = path("settings.txt");
        if (!fs::exists(p)) return;
        std::ifstream is(p);
        if (!is) throw exc::StorageError("Не удалось открыть файл: " + p.string());
        std::string header;
        std::getline(is, header);
        if (header.rfind("#SBP;settings;", 0) != 0) {
            throw exc::StorageError("Файл «settings.txt», строка 1: неверный заголовок файла");
        }
        try { is >> settings; }
        catch (const exc::BankingException& e) {
            throw exc::StorageError("Файл «settings.txt», строка 2: " + std::string(e.what()));
        }
    }

    // Загружает счета из бинарного файла accounts.bin.
    void Database::loadAccounts() {
        const auto p = path("accounts.bin");
        if (!fs::exists(p)) return;
        std::ifstream is(p, std::ios::binary);
        if (!is) throw exc::StorageError("Не удалось открыть файл: " + p.string());
        try {
            char magic[4];
            is.read(magic, 4);
            if (!is || !std::equal(magic, magic + 4, kAccMagic)) {
                throw exc::StorageError("неверная сигнатура файла");
            }
            if (util::readPod<std::uint32_t>(is) != kVersion) throw exc::StorageError("неподдерживаемая версия формата");
            const auto count = util::readPod<std::uint64_t>(is);
            for (std::uint64_t i = 0; i < count; ++i) accounts.add(AccountFactory::fromBinary(is));
        }
        catch (const exc::BankingException& e) {
            throw exc::StorageError("accounts.bin: " + std::string(e.what()));
        }
    }

    // Загружает журнал операций из бинарного файла transactions.bin и строит индекс по счетам.
    void Database::loadJournal() {
        const auto p = path("transactions.bin");
        if (!fs::exists(p)) return;
        std::ifstream is(p, std::ios::binary);
        if (!is) throw exc::StorageError("Не удалось открыть файл: " + p.string());
        try {
            char magic[4];
            is.read(magic, 4);
            if (!is || !std::equal(magic, magic + 4, kTxMagic)) {
                throw exc::StorageError("неверная сигнатура файла");
            }
            if (util::readPod<std::uint32_t>(is) != kVersion) throw exc::StorageError("неподдерживаемая версия формата");
            while (is.peek() != std::char_traits<char>::eof()) {
                auto tx = TransactionFactory::fromBinary(is);
                journal.push_back(tx);
                if (!tx->fromNumber().empty()) index_.emplace(tx->fromNumber(), tx);
                if (!tx->toNumber().empty()) index_.emplace(tx->toNumber(), tx);
            }
        }
        catch (const exc::BankingException& e) {
            throw exc::StorageError("transactions.bin: " + std::string(e.what()));
        }
    }

    // Сохраняет список банков в текстовый файл.
    void Database::saveBanks() const { banks.saveText(path("banks.txt"), "banks"); }

    // Сохраняет список клиентов в текстовый файл.
    void Database::saveClients() const { clients.saveText(path("clients.txt"), "clients"); }

    // Сохраняет привязки телефонов в текстовый файл.
    void Database::saveBindings() const { bindings.saveText(path("bindings.txt"), "bindings"); }

    // Сохраняет пользователей в текстовый файл.
    void Database::saveUsers() const { users.saveText(path("users.txt"), "users"); }

    // Сохраняет настройки системы в текстовый файл.
    void Database::saveSettings() const {
        atomicWrite(path("settings.txt"), std::ios::out, [&](std::ostream& os) {
            os << "#SBP;settings;1\n" << settings;
            });
    }

    // Сохраняет счета в бинарный файл.
    void Database::saveAccounts() const {
        atomicWrite(path("accounts.bin"), std::ios::out | std::ios::binary, [&](std::ostream& os) {
            os.write(kAccMagic, 4);
            util::writePod<std::uint32_t>(os, kVersion);
            util::writePod<std::uint64_t>(os, accounts.size());
            for (const auto& kv : accounts.items()) kv.second->writeBinary(os);
            });
    }

    // Сохраняет все основные наборы данных.
    void Database::saveAll() const {
        saveSettings();
        saveBanks();
        saveClients();
        saveAccounts();
        saveBindings();
        saveUsers();
    }

    // Записывает заголовок бинарного журнала операций.
    void Database::writeJournalHeader(std::ostream& os) {
        os.write(kTxMagic, 4);
        util::writePod<std::uint32_t>(os, kVersion);
    }

    // Дописывает новую операцию в конец бинарного журнала и обновляет индекс в памяти.
    void Database::addToJournal(const TxPtr& tx) {
        const auto p = path("transactions.bin");
        if (!fs::exists(p)) {
            atomicWrite(p, std::ios::out | std::ios::binary, [](std::ostream& os) { writeJournalHeader(os); });
        }
        {
            std::ofstream os(p, std::ios::binary | std::ios::app);
            if (!os) throw exc::StorageError("Не удалось открыть журнал операций для дозаписи");
            tx->writeBinary(os);
            os.flush();
            if (!os) throw exc::StorageError("Ошибка записи в журнал операций");
        }
        journal.push_back(tx);
        if (!tx->fromNumber().empty()) index_.emplace(tx->fromNumber(), tx);
        if (!tx->toNumber().empty()) index_.emplace(tx->toNumber(), tx);
    }

    // Возвращает все операции, связанные с указанным номером счёта.
    Database::TxList Database::transactionsOf(const std::string& number) const {
        TxList out;
        auto range = index_.equal_range(number);
        for (auto it = range.first; it != range.second; ++it) {
            if (auto p = it->second.lock()) out.push_back(p);
        }
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    // Ищет банк по его 4-буквенному коду.
    std::shared_ptr<Bank> Database::bankByCode(const std::string& code) const {
        return banks.findIf([&](const Bank& b) { return b.code() == code; });
    }

    // Возвращает название банка по ID или заглушку, если банк не найден.
    std::string Database::bankName(int bankId) const {
        auto b = banks.find(bankId);
        return b ? b->name() : "(банк удалён)";
    }

    // Находит клиента-владельца указанного счёта.
    std::shared_ptr<Client> Database::ownerOf(const std::string& number) const {
        auto a = accounts.find(number);
        return a ? clients.find(a->clientId()) : nullptr;
    }

    // Возвращает ФИО владельца счёта или «—».
    std::string Database::ownerName(const std::string& number) const {
        auto c = ownerOf(number);
        return c ? c->fullName() : "—";
    }

    // Возвращает все счета конкретного клиента.
    std::vector<std::shared_ptr<Account>> Database::accountsOfClient(int clientId) const {
        return accounts.filter([&](const Account& a) { return a.clientId() == clientId; });
    }

    // Возвращает все номера телефонов, привязанные к счёту.
    std::vector<std::shared_ptr<PhoneBinding>> Database::bindingsOfAccount(const std::string& number) const {
        return bindings.filter([&](const PhoneBinding& b) { return b.accountNumber() == number; });
    }

    // Проверяет ссылочную целостность между клиентами, банками, счетами, привязками и пользователями.
    void Database::validateIntegrity() const {
        for (const auto& kv : clients.items()) {
            if (!banks.contains(kv.second->bankId())) {
                throw exc::DataError("Клиент «" + kv.second->fullName() + "» ссылается на несуществующий банк");
            }
        }
        for (const auto& kv : accounts.items()) {
            const auto& a = *kv.second;
            auto c = clients.find(a.clientId());
            if (!c) throw exc::DataError("Счёт " + a.number() + " ссылается на несуществующего клиента");
            if (c->bankId() != a.bankId()) {
                throw exc::DataError("Счёт " + a.number() + ": банк счёта не совпадает с банком клиента");
            }
        }
        for (const auto& kv : bindings.items()) {
            auto a = accounts.find(kv.second->accountNumber());
            if (!a) throw exc::DataError("Привязка " + kv.first + " ссылается на несуществующий счёт");
            if (a->bankId() != kv.second->bankId()) {
                throw exc::DataError("Привязка " + kv.first + ": банк не совпадает с банком счёта");
            }
        }
        for (const auto& kv : users.items()) {
            const auto& u = *kv.second;
            if (u.role() == Role::Client && !clients.contains(u.linkedId())) {
                throw exc::DataError("Пользователь " + u.login() + " ссылается на несуществующего клиента");
            }
            if (u.role() == Role::Operator && !banks.contains(u.linkedId())) {
                throw exc::DataError("Оператор " + u.login() + " ссылается на несуществующий банк");
            }
        }
    }

    // Копирует файлы данных в каталог резервной копии с меткой времени.
    std::string Database::backup() const {
        const std::string name = util::fileTimestamp();
        const fs::path dst = backupDir_ / name;
        std::error_code ec;
        fs::create_directories(dst, ec);
        if (ec) throw exc::StorageError("Не удалось создать каталог резервной копии");
        for (const auto& e : fs::directory_iterator(dataDir_)) {
            if (!e.is_regular_file() || e.path().extension() == ".tmp") continue;
            fs::copy_file(e.path(), dst / e.path().filename(), fs::copy_options::overwrite_existing, ec);
            if (ec) throw exc::StorageError("Не удалось скопировать файл " + e.path().filename().string());
        }
        return name;
    }

    // Возвращает отсортированный список имён доступных резервных копий.
    std::vector<std::string> Database::listBackups() const {
        std::vector<std::string> names;
        std::error_code ec;
        if (!fs::exists(backupDir_, ec)) return names;
        for (const auto& e : fs::directory_iterator(backupDir_)) {
            if (e.is_directory()) names.push_back(e.path().filename().string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    // Восстанавливает файлы из выбранной резервной копии и перезагружает базу.
    void Database::restore(const std::string& name) {
        const fs::path src = backupDir_ / name;
        if (!fs::is_directory(src)) throw exc::DataError("Резервная копия не найдена: " + name);
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(src)) {
            if (!e.is_regular_file()) continue;
            fs::copy_file(e.path(), dataDir_ / e.path().filename(), fs::copy_options::overwrite_existing, ec);
            if (ec) throw exc::StorageError("Не удалось восстановить файл " + e.path().filename().string());
        }
        load();
    }
} // namespace sbp::storage