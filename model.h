#pragma once
#include <array>
#include <ctime>
#include <istream>
#include <memory>
#include <ostream>
#include <string>
#include <vector>
#include "exc.h"

namespace sbp::model {
    enum class Role { Client = 0, Operator = 1, Admin = 2 };
    enum class UserStatus { Active = 0, Blocked = 1 };
    enum class BankStatus { Connected = 0, Disconnected = 1 };
    enum class AccountType { Debit = 0, Savings = 1, Premium = 2 };
    enum class AccountStatus { Open = 0, Blocked = 1, Closed = 2 };
    enum class TxStatus { Created = 0, Reserved = 1, Done = 2, Rejected = 3 };
    enum class TxKind { PhoneTransfer = 0, AccountTransfer = 1, CashDeposit = 2, CashWithdrawal = 3 };
    enum class FeeMode { None = 0, Fixed = 1, Percent = 2 };

    // Безопасно преобразует число из файла в значение перечисления с проверкой границ.
    template <class E>
    E enumFromInt(long long v, int maxValue, const char* what) {
        if (v < 0 || v > maxValue) {
            throw exc::DataError(std::string("Недопустимое значение поля «") + what + "»: " + std::to_string(v));
        }
        return static_cast<E>(v);
    }

    inline std::string toRu(Role r) {
        switch (r) {
        case Role::Client: return "Клиент";
        case Role::Operator: return "Оператор банка";
        case Role::Admin: return "Администратор";
        }
        return "?";
    }

    inline std::string toRu(UserStatus s) { return s == UserStatus::Active ? "Активен" : "Заблокирован"; }
    inline std::string toRu(BankStatus s) { return s == BankStatus::Connected ? "Подключён" : "Отключён"; }

    inline std::string toRu(AccountType t) {
        switch (t) {
        case AccountType::Debit: return "Дебетовый";
        case AccountType::Savings: return "Накопительный";
        case AccountType::Premium: return "Премиум";
        }
        return "?";
    }

    inline std::string toRu(AccountStatus s) {
        switch (s) {
        case AccountStatus::Open: return "Открыт";
        case AccountStatus::Blocked: return "Заблокирован";
        case AccountStatus::Closed: return "Закрыт";
        }
        return "?";
    }

    inline std::string toRu(TxStatus s) {
        switch (s) {
        case TxStatus::Created: return "Создана";
        case TxStatus::Reserved: return "Резерв";
        case TxStatus::Done: return "Выполнена";
        case TxStatus::Rejected: return "Отклонена";
        }
        return "?";
    }

    inline std::string toRu(TxKind k) {
        switch (k) {
        case TxKind::PhoneTransfer: return "Перевод по телефону";
        case TxKind::AccountTransfer: return "Перевод по счёту";
        case TxKind::CashDeposit: return "Внесение наличных";
        case TxKind::CashWithdrawal: return "Снятие наличных";
        }
        return "?";
    }

    inline std::string toRu(FeeMode m) {
        switch (m) {
        case FeeMode::None: return "Без комиссии";
        case FeeMode::Fixed: return "Фиксированная";
        case FeeMode::Percent: return "Процентная";
        }
        return "?";
    }

    // Денежная сумма в копейках для точных расчётов без погрешностей чисел с плавающей точкой.
    class Money {
    public:
        constexpr Money() : kop_(0) {}
        constexpr explicit Money(long long kopecks) : kop_(kopecks) {}

        static Money parse(const std::string& text);
        long long kopecks() const { return kop_; }
        std::string str() const;
        Money percent(double pct) const;
        Money scaled(double factor) const;

        Money operator-() const { return Money(-kop_); }
        Money& operator+=(Money o) { kop_ += o.kop_; return *this; }
        Money& operator-=(Money o) { kop_ -= o.kop_; return *this; }

        friend Money operator+(Money a, Money b) { return Money(a.kop_ + b.kop_); }
        friend Money operator-(Money a, Money b) { return Money(a.kop_ - b.kop_); }
        friend bool operator==(Money a, Money b) { return a.kop_ == b.kop_; }
        friend bool operator!=(Money a, Money b) { return a.kop_ != b.kop_; }
        friend bool operator<(Money a, Money b) { return a.kop_ < b.kop_; }
        friend bool operator>(Money a, Money b) { return a.kop_ > b.kop_; }
        friend bool operator<=(Money a, Money b) { return a.kop_ <= b.kop_; }
        friend bool operator>=(Money a, Money b) { return a.kop_ >= b.kop_; }

        friend std::ostream& operator<<(std::ostream& os, Money m);
        friend std::istream& operator>>(std::istream& is, Money& m);
    private:
        long long kop_;
    };

   // Абстрактный базовый класс сущности с ID, генерацией ID и текстовой сериализацией.
    class Entity {
    public:
        explicit Entity(int id = 0) : id_(id) {}
        virtual ~Entity() = default;

        int id() const { return id_; }
        void setId(int id) { id_ = id; reserveId(id); }

        virtual std::string typeName() const = 0;
        virtual std::vector<std::string> toFields() const = 0;
        virtual void fromFields(const std::vector<std::string>& f) = 0;

        static int nextId();
        static void reserveId(int usedId);
        static void resetIds();
        static void requireFields(const std::vector<std::string>& f, std::size_t n, const std::string& what);

        friend std::ostream& operator<<(std::ostream& os, const Entity& e);
        friend std::istream& operator>>(std::istream& is, Entity& e);
    protected:
        int id_;
    private:
        static int s_nextId;
    };

    // Абстрактный банковский счёт: баланс, резерв, операции и текстовая/бинарная сериализация.
    class Account : public Entity {
    public:
        Account() = default;
        Account(int id, const std::string& number, int clientId, int bankId);

        virtual AccountType type() const = 0;
        virtual std::string typeTitle() const = 0;
        virtual Money availableBalance() const;
        virtual double feeFactor() const { return 1.0; }

        const std::string& number() const { return number_; }
        int clientId() const { return clientId_; }
        int bankId() const { return bankId_; }
        Money balance() const { return balance_; }
        Money reserved() const { return reserved_; }
        std::time_t openedAt() const { return opened_; }
        AccountStatus status() const { return status_; }
        bool isOpen() const { return status_ == AccountStatus::Open; }
        void setStatus(AccountStatus s) { status_ = s; }

        bool canDebit(const Money& amount) const;
        bool canDebit(const Money& amount, const Money& fee) const;

        void reserve(Money total);
        void releaseReserve(Money total);
        void commitDebit(Money total);
        void credit(Money amount);
        void debit(Money amount);

        Account& operator+=(Money m) { credit(m); return *this; }
        Account& operator-=(Money m) { debit(m); return *this; }

        std::string typeName() const override { return "Account"; }
        std::vector<std::string> toFields() const override;
        void fromFields(const std::vector<std::string>& f) override;

        void writeBinary(std::ostream& os) const;
        void readBinary(std::istream& is);

        friend bool operator<(const Account& a, const Account& b) { return a.number_ < b.number_; }
        friend bool operator==(const Account& a, const Account& b) { return a.number_ == b.number_; }
    protected:
        virtual std::string extraToText() const { return "0"; }
        virtual void extraFromText(const std::string&) {}
        virtual void writeExtra(std::ostream&) const {}
        virtual void readExtra(std::istream&) {}

        std::string number_;
        int clientId_ = 0;
        int bankId_ = 0;
        Money balance_{};
        Money reserved_{};
        std::time_t opened_ = 0;
        AccountStatus status_ = AccountStatus::Open;
    };

    // Обычный дебетовый счёт.
    class DebitAccount : public Account {
    public:
        using Account::Account;
        AccountType type() const override { return AccountType::Debit; }
        std::string typeTitle() const override { return toRu(AccountType::Debit); }
    };

    // Накопительный счёт с неснижаемым остатком.
    class SavingsAccount : public Account {
    public:
        using Account::Account;
        static const Money kMinRemainder;
        AccountType type() const override { return AccountType::Savings; }
        std::string typeTitle() const override { return toRu(AccountType::Savings); }
        Money availableBalance() const override;
    };

    // Премиум-счёт с овердрафтом и скидкой 50% на комиссию.
    class PremiumDebitAccount : public DebitAccount {
    public:
        using DebitAccount::DebitAccount;
        AccountType type() const override { return AccountType::Premium; }
        std::string typeTitle() const override { return toRu(AccountType::Premium); }
        Money availableBalance() const override;
        double feeFactor() const override { return 0.5; }
        Money overdraft() const { return overdraft_; }
        void setOverdraft(Money m) { overdraft_ = m; }
    protected:
        std::string extraToText() const override { return std::to_string(overdraft_.kopecks()); }
        void extraFromText(const std::string& s) override;
        void writeExtra(std::ostream& os) const override;
        void readExtra(std::istream& is) override;
    private:
        Money overdraft_{};
    };

    // Фабрика создания объектов счетов по типу или из бинарного потока.
    class AccountFactory {
    public:
        static std::shared_ptr<Account> create(AccountType type, int id, const std::string& number,
            int clientId, int bankId, Money overdraft = Money());
        static std::shared_ptr<Account> fromBinary(std::istream& is);
    };

    // Банк-участник платёжной системы.
    class Bank : public Entity {
    public:
        Bank() = default;
        Bank(int id, const std::string& code, const std::string& name)
            : Entity(id), code_(code), name_(name) {
        }

        const std::string& code() const { return code_; }
        const std::string& name() const { return name_; }
        BankStatus status() const { return status_; }
        bool isConnected() const { return status_ == BankStatus::Connected; }
        void setName(const std::string& n) { name_ = n; }
        void setStatus(BankStatus s) { status_ = s; }

        std::string typeName() const override { return "Bank"; }
        std::vector<std::string> toFields() const override;
        void fromFields(const std::vector<std::string>& f) override;
    private:
        std::string code_;
        std::string name_;
        BankStatus status_ = BankStatus::Connected;
    };

    // Клиент банка — владелец счетов.
    class Client : public Entity {
    public:
        Client() = default;
        Client(int id, const std::string& fullName, int bankId, const std::string& phone)
            : Entity(id), fullName_(fullName), bankId_(bankId), phone_(phone) {
        }

        const std::string& fullName() const { return fullName_; }
        int bankId() const { return bankId_; }
        const std::string& phone() const { return phone_; }
        UserStatus status() const { return status_; }
        bool isActive() const { return status_ == UserStatus::Active; }
        void setFullName(const std::string& n) { fullName_ = n; }
        void setPhone(const std::string& p) { phone_ = p; }
        void setStatus(UserStatus s) { status_ = s; }

        std::string typeName() const override { return "Client"; }
        std::vector<std::string> toFields() const override;
        void fromFields(const std::vector<std::string>& f) override;
    private:
        std::string fullName_;
        int bankId_ = 0;
        std::string phone_;
        UserStatus status_ = UserStatus::Active;
    };

    // Привязка номера телефона к счёту в выбранном банке.
    class PhoneBinding : public Entity {
    public:
        PhoneBinding() = default;
        PhoneBinding(int id, const std::string& phone, int bankId, const std::string& accountNumber)
            : Entity(id), phone_(phone), bankId_(bankId), account_(accountNumber) {
        }

        const std::string& phone() const { return phone_; }
        int bankId() const { return bankId_; }
        const std::string& accountNumber() const { return account_; }

        std::string typeName() const override { return "Binding"; }
        std::vector<std::string> toFields() const override;
        void fromFields(const std::vector<std::string>& f) override;
        friend bool operator==(const PhoneBinding& a, const PhoneBinding& b) { return a.phone_ == b.phone_; }
    private:
        std::string phone_;
        int bankId_ = 0;
        std::string account_;
    };

    // Настройки лимитов, тарифов комиссии и параметров безопасности системы.
    class Settings {
    public:
        static Settings defaults();
        Money singleLimit(AccountType t) const { return limits_[static_cast<std::size_t>(t)].single; }
        Money dailyLimit(AccountType t) const { return limits_[static_cast<std::size_t>(t)].daily; }
        void setLimits(AccountType t, Money single, Money daily);

        FeeMode feeMode() const { return feeMode_; }
        Money fixedFee() const { return fixedFee_; }
        double feePercent() const { return feePercent_; }
        Money feeMin() const { return feeMin_; }
        Money feeMax() const { return feeMax_; }
        void setFee(FeeMode mode, Money fixedFee, double percent, Money minFee, Money maxFee);

        int maxFailedLogins() const { return maxFailed_; }
        Money fraudAmount() const { return fraudAmount_; }
        int maxOpsPerMinute() const { return maxOps_; }
        Money premiumOverdraft() const { return overdraft_; }
        void setSecurity(int maxFailedLogins, Money fraudAmount, int maxOpsPerMinute, Money overdraft);

        friend std::ostream& operator<<(std::ostream& os, const Settings& s);
        friend std::istream& operator>>(std::istream& is, Settings& s);
    private:
        struct LimitPair { Money single; Money daily; };
        std::array<LimitPair, 3> limits_{};
        FeeMode feeMode_ = FeeMode::Percent;
        Money fixedFee_{};
        double feePercent_ = 0.5;
        Money feeMin_{};
        Money feeMax_{};
        int maxFailed_ = 3;
        Money fraudAmount_{};
        int maxOps_ = 5;
        Money overdraft_{};
    };

    // Базовый класс финансовой операции (перевод или кассовая операция).
    class Transaction : public Entity {
    public:
        Transaction() = default;
        Transaction(int id, const std::string& from, const std::string& to, Money amount, const std::string& comment);

        virtual TxKind kind() const = 0;
        virtual std::string details() const = 0;
        std::string kindTitle() const { return toRu(kind()); }

        std::time_t time() const { return time_; }
        Money amount() const { return amount_; }
        Money fee() const { return fee_; }
        Money totalDebit() const { return amount_ + fee_; }
        const std::string& fromNumber() const { return from_; }
        const std::string& toNumber() const { return to_; }
        TxStatus status() const { return status_; }
        const std::string& reason() const { return reason_; }
        const std::string& comment() const { return comment_; }

        void setTo(const std::string& n) { to_ = n; }
        void setFee(Money f) { fee_ = f; }
        void setStatus(TxStatus s, const std::string& reason = "") { status_ = s; reason_ = reason; }

        bool involves(const std::string& acc) const { return !acc.empty() && (from_ == acc || to_ == acc); }
        bool isTransfer() const { return kind() == TxKind::PhoneTransfer || kind() == TxKind::AccountTransfer; }
        Money deltaFor(const std::string& acc) const;

        std::string typeName() const override { return "Transaction"; }
        std::vector<std::string> toFields() const override;
        void fromFields(const std::vector<std::string>& f) override;
        void writeBinary(std::ostream& os) const;
        void readBinary(std::istream& is);
    protected:
        virtual void writeExtra(std::ostream&) const {}
        virtual void readExtra(std::istream&) {}
        virtual std::string extraToText() const { return ""; }
        virtual void extraFromText(const std::string&) {}

        std::time_t time_ = 0;
        Money amount_{};
        Money fee_{};
        std::string from_;
        std::string to_;
        TxStatus status_ = TxStatus::Created;
        std::string reason_;
        std::string comment_;
    };

    // Перевод средств между счетами (внутрибанковский или межбанковский).
    class Transfer : public Transaction {
    public:
        using Transaction::Transaction;
        bool interbank() const { return interbank_; }
        void setInterbank(bool v) { interbank_ = v; }
    protected:
        void writeExtra(std::ostream& os) const override;
        void readExtra(std::istream& is) override;
        std::string extraToText() const override { return interbank_ ? "1" : "0"; }
        void extraFromText(const std::string& s) override { interbank_ = (s == "1" || s.rfind("1|", 0) == 0); }
    private:
        bool interbank_ = false;
    };

    // Перевод по номеру телефона получателя.
    class PhoneTransfer : public Transfer {
    public:
        PhoneTransfer() = default;
        PhoneTransfer(int id, const std::string& from, const std::string& phone, Money amount, const std::string& comment)
            : Transfer(id, from, "", amount, comment), phone_(phone) {
        }

        TxKind kind() const override { return TxKind::PhoneTransfer; }
        std::string details() const override { return "Перевод по номеру телефона " + phone_; }
        const std::string& phone() const { return phone_; }
    protected:
        void writeExtra(std::ostream& os) const override;
        void readExtra(std::istream& is) override;
        std::string extraToText() const override { return Transfer::extraToText() + "|" + phone_; }
        void extraFromText(const std::string& s) override;
    private:
        std::string phone_;
    };

    // Перевод по номеру счёта получателя.
    class AccountTransfer : public Transfer {
    public:
        AccountTransfer() = default;
        AccountTransfer(int id, const std::string& from, const std::string& to, Money amount, const std::string& comment)
            : Transfer(id, from, to, amount, comment) {
        }

        TxKind kind() const override { return TxKind::AccountTransfer; }
        std::string details() const override { return "Перевод по номеру счёта"; }
    };

    // Кассовая операция (внесение или снятие наличных).
    class CashOperation : public Transaction {
    public:
        CashOperation() = default;
        CashOperation(int id, const std::string& account, Money amount, bool deposit)
            : Transaction(id, deposit ? "" : account, deposit ? account : "", amount, ""), deposit_(deposit) {
        }

        TxKind kind() const override { return deposit_ ? TxKind::CashDeposit : TxKind::CashWithdrawal; }
        std::string details() const override {
            return deposit_ ? "Внесение наличных через кассу" : "Выдача наличных через кассу";
        }
        void setDeposit(bool d) { deposit_ = d; }
    private:
        bool deposit_ = true;
    };

    // Фабрика создания операций.
    class TransactionFactory {
    public:
        static std::shared_ptr<Transaction> create(TxKind kind);
        static std::shared_ptr<Transaction> fromBinary(std::istream& is);
    };

    // Базовый класс учётной записи пользователя системы.
    class User : public Entity {
    public:
        User() = default;
        User(int id, const std::string& login, int linkedId)
            : Entity(id), login_(login), linkedId_(linkedId) {
        }

        virtual Role role() const = 0;
        const std::string& login() const { return login_; }
        const std::string& salt() const { return salt_; }
        const std::string& passwordHash() const { return hash_; }
        UserStatus status() const { return status_; }
        bool isActive() const { return status_ == UserStatus::Active; }
        int failedAttempts() const { return failed_; }
        int linkedId() const { return linkedId_; }
        bool mustChangePassword() const { return mustChange_; }
        std::string roleTitle() const { return toRu(role()); }

        void setLogin(const std::string& l) { login_ = l; }
        void setCredentials(const std::string& salt, const std::string& hash, bool mustChange) {
            salt_ = salt;
            hash_ = hash;
            mustChange_ = mustChange;
        }
        void setStatus(UserStatus s) { status_ = s; }
        void setLinkedId(int id) { linkedId_ = id; }
        void registerFailure() { ++failed_; }
        void resetFailures() { failed_ = 0; }

        std::string typeName() const override { return "User"; }
        std::vector<std::string> toFields() const override;
        void fromFields(const std::vector<std::string>& f) override;
    private:
        std::string login_;
        std::string salt_;
        std::string hash_;
        UserStatus status_ = UserStatus::Active;
        int failed_ = 0;
        int linkedId_ = 0;
        bool mustChange_ = false;
    };

    class ClientUser : public User {
    public:
        using User::User;
        Role role() const override { return Role::Client; }
    };

    class OperatorUser : public User {
    public:
        using User::User;
        Role role() const override { return Role::Operator; }
    };

    class AdminUser : public User {
    public:
        using User::User;
        Role role() const override { return Role::Admin; }
    };

    // Фабрика создания пользователей по роли или строке из файла.
    class UserFactory {
    public:
        static std::shared_ptr<User> create(Role role, int id, const std::string& login, int linkedId);
        static std::shared_ptr<User> fromLine(const std::string& line);
    };
} // namespace sbp::model