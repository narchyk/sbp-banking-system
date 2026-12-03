#include "model.h"
#include "util.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <regex>

namespace sbp::model {
    int Entity::s_nextId = 1;

    // Генерирует следующий свободный идентификатор сущности.
    int Entity::nextId() { return s_nextId++; }

    // Резервирует уже использованный ID при загрузке из файла.
    void Entity::reserveId(int usedId) { if (usedId >= s_nextId) s_nextId = usedId + 1; }

    // Сбрасывает счётчик идентификаторов в начальное состояние.
    void Entity::resetIds() { s_nextId = 1; }

    // Проверяет, что количество разобранных полей совпадает с ожидаемым.
    void Entity::requireFields(const std::vector<std::string>& f, std::size_t n, const std::string& what) {
        if (f.size() != n) {
            throw exc::DataError("Запись «" + what + "»: ожидалось полей " + std::to_string(n) +
                ", получено " + std::to_string(f.size()));
        }
    }

    // Записывает сущность в поток в виде одной строки с полями через ';'.
    std::ostream& operator<<(std::ostream& os, const Entity& e) {
        return os << util::joinFields(e.toFields());
    }

    // Считывает строку из потока и заполняет поля сущности.
    std::istream& operator>>(std::istream& is, Entity& e) {
        std::string line;
        if (!std::getline(is, line)) return is;
        e.fromFields(util::splitFields(line));
        return is;
    }

    // Разбирает денежную сумму из строки (например, "125,50" или "125.5") в Money.
    Money Money::parse(const std::string& text) {
        std::string t;
        for (char c : util::trim(text)) if (c != ' ') t += c;
        for (char& c : t) if (c == ',') c = '.';
        static const std::regex re(R"(^-?\d{1,12}(\.\d{1,2})?$)");
        if (!std::regex_match(t, re)) {
            throw exc::DataError("Некорректная сумма. Пример: 125,50 (не более 2 знаков после запятой)");
        }
        const bool neg = t[0] == '-';
        if (neg) t.erase(0, 1);
        const std::size_t dot = t.find('.');
        long long rub = std::stoll(t.substr(0, dot));
        long long cop = 0;
        if (dot != std::string::npos) {
            std::string frac = t.substr(dot + 1);
            if (frac.size() == 1) frac += '0';
            cop = std::stoll(frac);
        }
        long long total = rub * 100 + cop;
        return Money(neg ? -total : total);
    }

    // Форматирует сумму в читаемый вид с разделителями тысяч и запятой: «1 234,56».
    std::string Money::str() const {
        long long v = kop_ < 0 ? -kop_ : kop_;
        std::string rub = std::to_string(v / 100);
        std::string grouped;
        for (std::size_t i = 0; i < rub.size(); ++i) {
            if (i && (rub.size() - i) % 3 == 0) grouped += ' ';
            grouped += rub[i];
        }
        const int c = static_cast<int>(v % 100);
        return std::string(kop_ < 0 ? "-" : "") + grouped + "," + (c < 10 ? "0" : "") + std::to_string(c);
    }

    // Вычисляет указанный процент от суммы с округлением до ближайшей копейки.
    Money Money::percent(double pct) const {
        return Money(static_cast<long long>(std::llround(static_cast<double>(kop_) * pct / 100.0)));
    }

    // Умножает сумму на вещественный множитель с округлением.
    Money Money::scaled(double f) const {
        return Money(static_cast<long long>(std::llround(static_cast<double>(kop_) * f)));
    }

    // Выводит сумму в поток с валютой BYN.
    std::ostream& operator<<(std::ostream& os, Money m) { return os << m.str() << " BYN"; }

    // Считывает сумму из потока в переменную Money.
    std::istream& operator>>(std::istream& is, Money& m) {
        std::string token;
        if (!(is >> token)) return is;
        try { m = Money::parse(token); }
        catch (const exc::DataError&) { is.setstate(std::ios::failbit); }
        return is;
    }

    const Money SavingsAccount::kMinRemainder = Money(1000);

    // Конструктор счёта с инициализацией базовых полей и даты открытия.
    Account::Account(int id, const std::string& number, int clientId, int bankId)
        : Entity(id), number_(number), clientId_(clientId), bankId_(bankId), opened_(util::now()) {
    }

    // Возвращает доступный остаток с учётом зарезервированных средств.
    Money Account::availableBalance() const { return balance_ - reserved_; }

    // Проверяет возможность списания суммы с учётом доступного остатка.
    bool Account::canDebit(const Money& amount) const {
        return amount > Money(0) && availableBalance() >= amount;
    }

    // Перегрузка проверки списания с учётом комиссии.
    bool Account::canDebit(const Money& amount, const Money& fee) const {
        return canDebit(amount + fee);
    }

    // Резервирует средства на счёте на время проведения перевода.
    void Account::reserve(Money total) {
        if (!canDebit(total)) throw exc::DataError("Недостаточно средств на счёте");
        reserved_ += total;
    }

    // Снимает резерв средств (например, при ошибке зачисления).
    void Account::releaseReserve(Money total) {
        reserved_ -= total;
        if (reserved_ < Money(0)) reserved_ = Money(0);
    }

    // Окончательно списывает зарезервированные средства с баланса.
    void Account::commitDebit(Money total) {
        reserved_ -= total;
        balance_ -= total;
    }

    // Зачисляет положительную сумму на счёт.
    void Account::credit(Money amount) {
        if (amount <= Money(0)) throw exc::DataError("Сумма зачисления должна быть положительной");
        balance_ += amount;
    }

    // Списывает сумму со счёта при наличии достаточных средств.
    void Account::debit(Money amount) {
        if (!canDebit(amount)) throw exc::DataError("Недостаточно средств на счёте");
        balance_ -= amount;
    }

    // Сериализует счёт в набор строковых полей для текстового хранения.
    std::vector<std::string> Account::toFields() const {
        return {
            typeName(), std::to_string(id_), std::to_string(static_cast<int>(type())), number_,
            std::to_string(clientId_), std::to_string(bankId_), std::to_string(balance_.kopecks()),
            std::to_string(reserved_.kopecks()), std::to_string(static_cast<long long>(opened_)),
            std::to_string(static_cast<int>(status_)), extraToText()
        };
    }

    // Восстанавливает поля счёта из текстовых полей.
    void Account::fromFields(const std::vector<std::string>& f) {
        requireFields(f, 11, "Счёт");
        setId(util::parseInt(f[1], "id"));
        number_ = f[3];
        clientId_ = util::parseInt(f[4], "clientId");
        bankId_ = util::parseInt(f[5], "bankId");
        balance_ = Money(util::parseLongLong(f[6], "баланс"));
        reserved_ = Money(util::parseLongLong(f[7], "резерв"));
        opened_ = static_cast<std::time_t>(util::parseLongLong(f[8], "дата"));
        status_ = enumFromInt<AccountStatus>(util::parseInt(f[9], "статус"), 2, "статус счёта");
        extraFromText(f[10]);
    }

    // Записывает данные счёта в бинарный поток.
    void Account::writeBinary(std::ostream& os) const {
        util::writePod<std::uint8_t>(os, static_cast<std::uint8_t>(type()));
        util::writePod<std::int32_t>(os, id_);
        util::writeString(os, number_);
        util::writePod<std::int32_t>(os, clientId_);
        util::writePod<std::int32_t>(os, bankId_);
        util::writePod<std::int64_t>(os, balance_.kopecks());
        util::writePod<std::int64_t>(os, reserved_.kopecks());
        util::writePod<std::int64_t>(os, static_cast<std::int64_t>(opened_));
        util::writePod<std::uint8_t>(os, static_cast<std::uint8_t>(status_));
        writeExtra(os);
    }

    // Считывает данные счёта из бинарного потока.
    void Account::readBinary(std::istream& is) {
        setId(util::readPod<std::int32_t>(is));
        number_ = util::readString(is);
        clientId_ = util::readPod<std::int32_t>(is);
        bankId_ = util::readPod<std::int32_t>(is);
        balance_ = Money(util::readPod<std::int64_t>(is));
        reserved_ = Money(util::readPod<std::int64_t>(is));
        opened_ = static_cast<std::time_t>(util::readPod<std::int64_t>(is));
        status_ = enumFromInt<AccountStatus>(util::readPod<std::uint8_t>(is), 2, "статус счёта");
        readExtra(is);
    }

    // Для накопительного счёта учитывает резерв и неснижаемый остаток.
    Money SavingsAccount::availableBalance() const {
        Money x = balance_ - reserved_ - kMinRemainder;
        return x < Money(0) ? Money(0) : x;
    }

    // Для премиум-счёта добавляет разрешённый овердрафт.
    Money PremiumDebitAccount::availableBalance() const {
        return DebitAccount::availableBalance() + overdraft_;
    }

    // Загружает размер овердрафта из текстового поля.
    void PremiumDebitAccount::extraFromText(const std::string& s) {
        overdraft_ = Money(util::parseLongLong(s, "овердрафт"));
    }

    // Записывает овердрафт в бинарный поток.
    void PremiumDebitAccount::writeExtra(std::ostream& os) const {
        util::writePod<std::int64_t>(os, overdraft_.kopecks());
    }

    // Считывает овердрафт из бинарного потока.
    void PremiumDebitAccount::readExtra(std::istream& is) {
        overdraft_ = Money(util::readPod<std::int64_t>(is));
    }

    // Создаёт экземпляр нужного подкласса счёта.
    std::shared_ptr<Account> AccountFactory::create(AccountType type, int id, const std::string& number,
        int clientId, int bankId, Money overdraft) {
        switch (type) {
        case AccountType::Debit: return std::make_shared<DebitAccount>(id, number, clientId, bankId);
        case AccountType::Savings: return std::make_shared<SavingsAccount>(id, number, clientId, bankId);
        case AccountType::Premium: {
            auto p = std::make_shared<PremiumDebitAccount>(id, number, clientId, bankId);
            p->setOverdraft(overdraft);
            return p;
        }
        }
        throw exc::DataError("Неизвестный тип счёта");
    }

    // Восстанавливает счёт из бинарного потока по его тегу типа.
    std::shared_ptr<Account> AccountFactory::fromBinary(std::istream& is) {
        const auto tag = util::readPod<std::uint8_t>(is);
        auto t = enumFromInt<AccountType>(tag, 2, "тип счёта");
        auto acc = create(t, 0, "", 0, 0);
        acc->readBinary(is);
        return acc;
    }

    // Сериализует банк в поля строки.
    std::vector<std::string> Bank::toFields() const {
        return { typeName(), std::to_string(id_), code_, name_, std::to_string(static_cast<int>(status_)) };
    }

    // Загружает данные банка из полей строки.
    void Bank::fromFields(const std::vector<std::string>& f) {
        requireFields(f, 5, "Банк");
        if (f[0] != "Bank") throw exc::DataError("Ожидалась запись Bank");
        setId(util::parseInt(f[1], "id"));
        code_ = f[2];
        name_ = f[3];
        if (!util::isValidBankCode(code_)) throw exc::DataError("Некорректный код банка: " + code_);
        status_ = enumFromInt<BankStatus>(util::parseInt(f[4], "статус"), 1, "статус банка");
    }

    // Сериализует клиента в поля строки.
    std::vector<std::string> Client::toFields() const {
        return { typeName(), std::to_string(id_), fullName_, std::to_string(bankId_),
                std::to_string(static_cast<int>(status_)), phone_ };
    }

    // Загружает данные клиента из полей строки.
    void Client::fromFields(const std::vector<std::string>& f) {
        requireFields(f, 6, "Клиент");
        if (f[0] != "Client") throw exc::DataError("Ожидалась запись Client");
        setId(util::parseInt(f[1], "id"));
        fullName_ = f[2];
        bankId_ = util::parseInt(f[3], "bankId");
        status_ = enumFromInt<UserStatus>(util::parseInt(f[4], "статус"), 1, "статус клиента");
        phone_ = f[5];
    }

    // Сериализует привязку телефона к счёту в поля строки.
    std::vector<std::string> PhoneBinding::toFields() const {
        return { typeName(), std::to_string(id_), phone_, std::to_string(bankId_), account_ };
    }

    // Загружает данные привязки телефона из полей строки.
    void PhoneBinding::fromFields(const std::vector<std::string>& f) {
        requireFields(f, 5, "Привязка");
        if (f[0] != "Binding") throw exc::DataError("Ожидалась запись Binding");
        setId(util::parseInt(f[1], "id"));
        phone_ = f[2];
        if (util::normalizePhone(phone_) != phone_) throw exc::DataError("Некорректный номер телефона: " + phone_);
        bankId_ = util::parseInt(f[3], "bankId");
        account_ = f[4];
    }

    // Возвращает набор настроек системы по умолчанию.
    Settings Settings::defaults() {
        Settings s;
        s.limits_[0] = { Money(300000), Money(1000000) };
        s.limits_[1] = { Money(50000), Money(100000) };
        s.limits_[2] = { Money(500000), Money(2000000) };
        s.feeMode_ = FeeMode::Percent;
        s.fixedFee_ = Money(100);
        s.feePercent_ = 0.5;
        s.feeMin_ = Money(30);
        s.feeMax_ = Money(1500);
        s.maxFailed_ = 3;
        s.fraudAmount_ = Money(400000);
        s.maxOps_ = 5;
        s.overdraft_ = Money(50000);
        return s;
    }

    // Устанавливает разовый и суточный лимиты для заданного типа счёта.
    void Settings::setLimits(AccountType t, Money single, Money daily) {
        if (single <= Money(0) || daily <= Money(0)) {
            throw exc::DataError("Лимиты должны быть положительными");
        }
        if (single > daily) {
            throw exc::DataError("Разовый лимит не может превышать суточный");
        }
        limits_[static_cast<std::size_t>(t)] = { single, daily };
    }

    // Устанавливает параметры комиссии за переводы.
    void Settings::setFee(FeeMode mode, Money fixedFee, double percent, Money minFee, Money maxFee) {
        if (fixedFee < Money(0) || minFee < Money(0) || maxFee < Money(0)) {
            throw exc::DataError("Комиссия не может быть отрицательной");
        }
        if (percent < 0 || percent > 20) throw exc::DataError("Процент комиссии должен быть от 0 до 20");
        if (minFee > maxFee) throw exc::DataError("Минимальная комиссия не может превышать максимальную");
        feeMode_ = mode;
        fixedFee_ = fixedFee;
        feePercent_ = percent;
        feeMin_ = minFee;
        feeMax_ = maxFee;
    }

    // Устанавливает параметры безопасности (попытки входа, антифрод, частота, овердрафт).
    void Settings::setSecurity(int maxFailed, Money fraud, int maxOps, Money overdraft) {
        if (maxFailed < 1 || maxFailed > 10) throw exc::DataError("Число попыток входа: от 1 до 10");
        if (fraud <= Money(0)) throw exc::DataError("Порог антифрода должен быть положительным");
        if (maxOps < 1 || maxOps > 100) throw exc::DataError("Операций в минуту: от 1 до 100");
        if (overdraft < Money(0)) throw exc::DataError("Овердрафт не может быть отрицательным");
        maxFailed_ = maxFailed;
        fraudAmount_ = fraud;
        maxOps_ = maxOps;
        overdraft_ = overdraft;
    }

    // Сохраняет настройки в поток в формате «ключ;значение».
    std::ostream& operator<<(std::ostream& os, const Settings& s) {
        auto kv = [&](const char* k, const std::string& v) { os << k << ';' << v << '\n'; };
        const char* names[3] = { "debit", "savings", "premium" };
        for (int i = 0; i < 3; ++i) {
            kv((std::string("single_") + names[i]).c_str(), std::to_string(s.limits_[i].single.kopecks()));
            kv((std::string("daily_") + names[i]).c_str(), std::to_string(s.limits_[i].daily.kopecks()));
        }
        kv("fee_mode", std::to_string(static_cast<int>(s.feeMode_)));
        kv("fee_fixed", std::to_string(s.fixedFee_.kopecks()));
        char pct[32];
        std::snprintf(pct, sizeof pct, "%.2f", s.feePercent_);
        kv("fee_percent", pct);
        kv("fee_min", std::to_string(s.feeMin_.kopecks()));
        kv("fee_max", std::to_string(s.feeMax_.kopecks()));
        kv("max_failed_logins", std::to_string(s.maxFailed_));
        kv("fraud_amount", std::to_string(s.fraudAmount_.kopecks()));
        kv("max_ops_per_minute", std::to_string(s.maxOps_));
        kv("premium_overdraft", std::to_string(s.overdraft_.kopecks()));
        return os;
    }

    // Считывает настройки из потока и проверяет их непротиворечивость.
    std::istream& operator>>(std::istream& is, Settings& s) {
        Settings r = Settings::defaults();
        std::string line;
        const char* names[3] = { "debit", "savings", "premium" };
        while (std::getline(is, line)) {
            line = util::trim(line);
            if (line.empty() || line[0] == '#') continue;
            const auto f = util::splitFields(line);
            if (f.size() != 2) throw exc::DataError("Строка настроек должна иметь вид «ключ;значение»");
            const std::string& k = f[0];
            const long long v = (k == "fee_percent") ? 0 : util::parseLongLong(f[1], k);
            bool known = false;
            for (int i = 0; i < 3; ++i) {
                if (k == std::string("single_") + names[i]) { r.limits_[i].single = Money(v); known = true; }
                if (k == std::string("daily_") + names[i]) { r.limits_[i].daily = Money(v); known = true; }
            }
            if (k == "fee_mode") { r.feeMode_ = enumFromInt<FeeMode>(v, 2, "режим комиссии"); known = true; }
            else if (k == "fee_fixed") { r.fixedFee_ = Money(v); known = true; }
            else if (k == "fee_percent") { r.feePercent_ = util::parseDouble(f[1], k); known = true; }
            else if (k == "fee_min") { r.feeMin_ = Money(v); known = true; }
            else if (k == "fee_max") { r.feeMax_ = Money(v); known = true; }
            else if (k == "max_failed_logins") { r.maxFailed_ = static_cast<int>(v); known = true; }
            else if (k == "fraud_amount") { r.fraudAmount_ = Money(v); known = true; }
            else if (k == "max_ops_per_minute") { r.maxOps_ = static_cast<int>(v); known = true; }
            else if (k == "premium_overdraft") { r.overdraft_ = Money(v); known = true; }
            if (!known) throw exc::DataError("Неизвестный параметр настроек: " + k);
        }
        for (int i = 0; i < 3; ++i) r.setLimits(static_cast<AccountType>(i), r.limits_[i].single, r.limits_[i].daily);
        r.setFee(r.feeMode_, r.fixedFee_, r.feePercent_, r.feeMin_, r.feeMax_);
        r.setSecurity(r.maxFailed_, r.fraudAmount_, r.maxOps_, r.overdraft_);
        s = r;
        return is;
    }

    // Конструктор операции с фиксацией времени создания.
    Transaction::Transaction(int id, const std::string& from, const std::string& to, Money amount, const std::string& comment)
        : Entity(id), time_(util::now()), amount_(amount), from_(from), to_(to), comment_(comment) {
    }

    // Вычисляет изменение остатка указанного счёта по выполненной операции.
    Money Transaction::deltaFor(const std::string& acc) const {
        if (status_ != TxStatus::Done || acc.empty()) return Money(0);
        Money d(0);
        if (to_ == acc) d += amount_;
        if (from_ == acc) d -= totalDebit();
        return d;
    }

    // Преобразует операцию в список текстовых полей.
    std::vector<std::string> Transaction::toFields() const {
        return {
            typeName(), std::to_string(id_), std::to_string(static_cast<int>(kind())),
            std::to_string(static_cast<long long>(time_)), std::to_string(amount_.kopecks()),
            std::to_string(fee_.kopecks()), from_, to_, std::to_string(static_cast<int>(status_)),
            reason_, comment_, extraToText()
        };
    }

    // Восстанавливает операцию из текстовых полей.
    void Transaction::fromFields(const std::vector<std::string>& f) {
        requireFields(f, 12, "Операция");
        setId(util::parseInt(f[1], "id"));
        time_ = static_cast<std::time_t>(util::parseLongLong(f[3], "время"));
        amount_ = Money(util::parseLongLong(f[4], "сумма"));
        fee_ = Money(util::parseLongLong(f[5], "комиссия"));
        from_ = f[6];
        to_ = f[7];
        status_ = enumFromInt<TxStatus>(util::parseInt(f[8], "статус"), 3, "статус операции");
        reason_ = f[9];
        comment_ = f[10];
        extraFromText(f[11]);
    }

    // Записывает операцию в бинарный журнал.
    void Transaction::writeBinary(std::ostream& os) const {
        util::writePod<std::uint8_t>(os, static_cast<std::uint8_t>(kind()));
        util::writePod<std::int32_t>(os, id_);
        util::writePod<std::int64_t>(os, static_cast<std::int64_t>(time_));
        util::writePod<std::int64_t>(os, amount_.kopecks());
        util::writePod<std::int64_t>(os, fee_.kopecks());
        util::writePod<std::uint8_t>(os, static_cast<std::uint8_t>(status_));
        util::writeString(os, from_);
        util::writeString(os, to_);
        util::writeString(os, reason_);
        util::writeString(os, comment_);
        writeExtra(os);
    }

    // Считывает операцию из бинарного журнала.
    void Transaction::readBinary(std::istream& is) {
        setId(util::readPod<std::int32_t>(is));
        time_ = static_cast<std::time_t>(util::readPod<std::int64_t>(is));
        amount_ = Money(util::readPod<std::int64_t>(is));
        fee_ = Money(util::readPod<std::int64_t>(is));
        status_ = enumFromInt<TxStatus>(util::readPod<std::uint8_t>(is), 3, "статус операции");
        from_ = util::readString(is);
        to_ = util::readString(is);
        reason_ = util::readString(is);
        comment_ = util::readString(is);
        readExtra(is);
    }

    // Записывает признак межбанковского перевода.
    void Transfer::writeExtra(std::ostream& os) const { util::writePod<std::uint8_t>(os, interbank_ ? 1 : 0); }

    // Считывает признак межбанковского перевода.
    void Transfer::readExtra(std::istream& is) { interbank_ = util::readPod<std::uint8_t>(is) != 0; }

    // Записывает признак перевода и номер телефона получателя.
    void PhoneTransfer::writeExtra(std::ostream& os) const {
        Transfer::writeExtra(os);
        util::writeString(os, phone_);
    }

    // Считывает признак перевода и номер телефона получателя.
    void PhoneTransfer::readExtra(std::istream& is) {
        Transfer::readExtra(is);
        phone_ = util::readString(is);
    }

    // Разбирает дополнительные текстовые поля перевода по телефону.
    void PhoneTransfer::extraFromText(const std::string& s) {
        const std::size_t pos = s.find('|');
        Transfer::extraFromText(s.substr(0, pos));
        phone_ = pos == std::string::npos ? "" : s.substr(pos + 1);
    }

    // Создаёт объект операции выбранного вида.
    std::shared_ptr<Transaction> TransactionFactory::create(TxKind kind) {
        switch (kind) {
        case TxKind::PhoneTransfer: return std::make_shared<PhoneTransfer>();
        case TxKind::AccountTransfer: return std::make_shared<AccountTransfer>();
        case TxKind::CashDeposit: { auto c = std::make_shared<CashOperation>(); c->setDeposit(true); return c; }
        case TxKind::CashWithdrawal: { auto c = std::make_shared<CashOperation>(); c->setDeposit(false); return c; }
        }
        throw exc::DataError("Неизвестный тип операции");
    }

    // Восстанавливает операцию из бинарного потока.
    std::shared_ptr<Transaction> TransactionFactory::fromBinary(std::istream& is) {
        const auto tag = util::readPod<std::uint8_t>(is);
        auto tx = create(enumFromInt<TxKind>(tag, 3, "тип операции"));
        tx->readBinary(is);
        return tx;
    }

    // Сериализует пользователя в текстовые поля.
    std::vector<std::string> User::toFields() const {
        return {
            typeName(), std::to_string(id_), std::to_string(static_cast<int>(role())),
            login_, salt_, hash_, std::to_string(static_cast<int>(status_)),
            std::to_string(failed_), std::to_string(linkedId_), mustChange_ ? "1" : "0"
        };
    }

    // Загружает пользователя из текстовых полей.
    void User::fromFields(const std::vector<std::string>& f) {
        requireFields(f, 10, "Пользователь");
        if (f[0] != "User") throw exc::DataError("Ожидалась запись User");
        setId(util::parseInt(f[1], "id"));
        login_ = f[3];
        salt_ = f[4];
        hash_ = f[5];
        status_ = enumFromInt<UserStatus>(util::parseInt(f[6], "статус"), 1, "статус пользователя");
        failed_ = util::parseInt(f[7], "неудачные попытки");
        linkedId_ = util::parseInt(f[8], "linkedId");
        mustChange_ = (f[9] == "1");
    }

    // Создаёт учётную запись пользователя нужной роли.
    std::shared_ptr<User> UserFactory::create(Role role, int id, const std::string& login, int linkedId) {
        switch (role) {
        case Role::Client: return std::make_shared<ClientUser>(id, login, linkedId);
        case Role::Operator: return std::make_shared<OperatorUser>(id, login, linkedId);
        case Role::Admin: return std::make_shared<AdminUser>(id, login, linkedId);
        }
        throw exc::DataError("Неизвестная роль пользователя");
    }

    // Восстанавливает пользователя конкретной роли из строки файла.
    std::shared_ptr<User> UserFactory::fromLine(const std::string& line) {
        const auto f = util::splitFields(line);
        Entity::requireFields(f, 10, "Пользователь");
        if (f[0] != "User") throw exc::DataError("Ожидалась запись User");
        const Role r = enumFromInt<Role>(util::parseInt(f[2], "роль"), 2, "роль пользователя");
        auto u = create(r, 0, "", 0);
        u->fromFields(f);
        return u;
    }
} // namespace sbp::model