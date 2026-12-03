#pragma once
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <vector>
#include "exc.h"
#include "model.h"

namespace sbp::storage {
    namespace fs = std::filesystem;

    // Безопасно записывает данные во временный файл и затем заменяет целевой файл.
    template <class Writer>
    void atomicWrite(const fs::path& path, std::ios::openmode mode, Writer writer) {
        fs::path tmp = path;
        tmp += ".tmp";
        {
            std::ofstream os(tmp, mode | std::ios::trunc);
            if (!os) throw exc::StorageError("Не удалось открыть файл для записи: " + path.string());
            writer(os);
            os.flush();
            if (!os) throw exc::StorageError("Ошибка записи в файл: " + path.string());
        }
        std::error_code ec;
        fs::rename(tmp, path, ec);
        if (ec) {
            fs::remove(path, ec);
            fs::rename(tmp, path, ec);
            if (ec) throw exc::StorageError("Не удалось заменить файл: " + path.string());
        }
    }

    // Шаблонный репозиторий сущностей в памяти с поиском, фильтрацией, сортировкой и сохранением в текст.
    template <class Key, class T>
    class Repository {
    public:
        using Ptr = std::shared_ptr<T>;
        using KeyFn = std::function<Key(const T&)>;

        Repository(KeyFn keyFn, const std::string& entityName)
            : keyFn_(keyFn), entityName_(entityName) {
        }

        void add(Ptr p) {
            const Key k = keyFn_(*p);
            if (items_.count(k)) throw exc::DataError(entityName_ + ": запись с таким ключом уже существует");
            items_.emplace(k, p);
        }

        Ptr find(const Key& k) const {
            auto it = items_.find(k);
            return it == items_.end() ? nullptr : it->second;
        }

        Ptr get(const Key& k) const {
            auto p = find(k);
            if (!p) throw exc::DataError(entityName_ + ": запись не найдена");
            return p;
        }

        bool contains(const Key& k) const { return items_.count(k) != 0; }
        bool remove(const Key& k) { return items_.erase(k) != 0; }
        std::size_t size() const { return items_.size(); }
        bool empty() const { return items_.empty(); }
        void clear() { items_.clear(); }
        const std::map<Key, Ptr>& items() const { return items_; }

        std::vector<Ptr> all() const {
            std::vector<Ptr> v;
            for (const auto& kv : items_) v.push_back(kv.second);
            return v;
        }

        template <class Pred>
        std::vector<Ptr> filter(Pred pred) const {
            std::vector<Ptr> v;
            for (const auto& kv : items_) if (pred(*kv.second)) v.push_back(kv.second);
            return v;
        }

        template <class Pred>
        Ptr findIf(Pred pred) const {
            auto it = std::find_if(items_.begin(), items_.end(), [&](const auto& kv) { return pred(*kv.second); });
            return it == items_.end() ? nullptr : it->second;
        }

        template <class Cmp>
        std::vector<Ptr> sorted(Cmp cmp) const {
            auto v = all();
            std::sort(v.begin(), v.end(), [&](const Ptr& a, const Ptr& b) { return cmp(*a, *b); });
            return v;
        }

        template <class Pred>
        std::size_t count(Pred pred) const { return filter(pred).size(); }

        void saveText(const fs::path& path, const std::string& tag) const {
            atomicWrite(path, std::ios::out, [&](std::ostream& os) {
                os << "#SBP;" << tag << ";1\n";
                for (const auto& kv : items_) os << *kv.second << '\n';
                });
        }

        void loadText(const fs::path& path, const std::string& tag,
            const std::function<Ptr(const std::string&)>& make) {
            if (!fs::exists(path)) return;
            std::ifstream is(path);
            if (!is) throw exc::StorageError("Не удалось открыть файл: " + path.string());
            const std::string name = path.filename().string();
            std::string line;
            int n = 0;
            bool header = false;
            while (std::getline(is, line)) {
                ++n;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                if (!header) {
                    if (line.rfind("#SBP;" + tag + ";", 0) != 0) {
                        throw exc::StorageError("Файл «" + name + "», строка " + std::to_string(n) + ": неверный заголовок файла");
                    }
                    header = true;
                    continue;
                }
                if (line[0] == '#') continue;
                try { add(make(line)); }
                catch (const exc::BankingException& e) {
                    throw exc::StorageError("Файл «" + name + "», строка " + std::to_string(n) + ": " + e.what());
                }
            }
            if (is.bad()) throw exc::StorageError("Ошибка чтения файла: " + path.string());
        }
    private:
        std::map<Key, Ptr> items_;
        KeyFn keyFn_;
        std::string entityName_;
    };

    // Центральное хранилище сущностей, настроек, журнала операций и резервных копий.
    class Database {
    public:
        using TxPtr = std::shared_ptr<model::Transaction>;
        using TxList = std::vector<TxPtr>;

        Database(const fs::path& dataDir, const fs::path& backupDir);

        Repository<int, model::Bank> banks;
        Repository<int, model::Client> clients;
        Repository<std::string, model::Account> accounts;
        Repository<std::string, model::PhoneBinding> bindings;
        Repository<std::string, model::User> users;
        model::Settings settings;
        TxList journal;

        void load();
        void saveBanks() const;
        void saveClients() const;
        void saveAccounts() const;
        void saveBindings() const;
        void saveUsers() const;
        void saveSettings() const;
        void saveAll() const;

        void addToJournal(const TxPtr& tx);
        TxList transactionsOf(const std::string& accountNumber) const;

        std::shared_ptr<model::Bank> bankByCode(const std::string& code) const;
        std::string bankName(int bankId) const;
        std::string ownerName(const std::string& accountNumber) const;
        std::shared_ptr<model::Client> ownerOf(const std::string& accountNumber) const;
        std::vector<std::shared_ptr<model::Account>> accountsOfClient(int clientId) const;
        std::vector<std::shared_ptr<model::PhoneBinding>> bindingsOfAccount(const std::string& number) const;
        bool isEmpty() const { return banks.empty() && users.empty(); }

        void validateIntegrity() const;

        std::string backup() const;
        std::vector<std::string> listBackups() const;
        void restore(const std::string& name);
        const fs::path& dataDir() const { return dataDir_; }
    private:
        void clearAll();
        void loadAccounts();
        void loadJournal();
        void loadSettings();
        fs::path path(const char* file) const { return dataDir_ / file; }
        static void writeJournalHeader(std::ostream& os);

        fs::path dataDir_;
        fs::path backupDir_;
        std::multimap<std::string, std::weak_ptr<model::Transaction>> index_;
    };
} // namespace sbp::storage