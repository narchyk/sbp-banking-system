#pragma once
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "model.h"
#include "storage.h"
#include "util.h"

namespace sbp::service {
    enum class EventType { Login, LoginFailed, UserChange, DataChange, TransferDone, TransferRejected, Cash, System };
    std::string toRu(EventType t);

    struct Event {
        EventType type = EventType::System;
        std::string text;
        std::string phone;
        std::string smsText;
        std::time_t time = 0;
        std::string actor;
    };

    // Интерфейс подписчика на события системы (паттерн «Наблюдатель»).
    class Observer {
    public:
        virtual ~Observer() = default;
        virtual void onEvent(const Event& e) = 0;
    };

    // Издатель событий, рассылающий уведомления всем подписанным наблюдателям.
    class Subject {
    public:
        void attach(std::shared_ptr<Observer> o) { observers_.push_back(o); }
        void setActor(const std::string& actor) { actor_ = actor; }
        const std::string& actor() const { return actor_; }
        void notify(const Event& e) const;
        void emit(EventType t, const std::string& text, const std::string& phone = "",
            const std::string& sms = "") const;
    private:
        std::vector<std::shared_ptr<Observer>> observers_;
        std::string actor_;
    };

    // Наблюдатель, записывающий события в файл audit.log и кольцевой буфер в памяти.
    class AuditObserver : public Observer {
    public:
        explicit AuditObserver(const std::filesystem::path& file, std::size_t capacity = 200)
            : file_(file), buffer_(capacity) {
        }
        void onEvent(const Event& e) override;
        std::vector<std::string> recent(std::size_t n) const { return buffer_.last(n); }
        const std::filesystem::path& file() const { return file_; }
    private:
        std::filesystem::path file_;
        util::LogBuffer buffer_;
    };

    // Наблюдатель для вывода SMS-уведомлений о поступлениях.
    class SmsNotifier : public Observer {
    public:
        void setEnabled(bool v) { enabled_ = v; }
        void onEvent(const Event& e) override;
    private:
        bool enabled_ = true;
    };

    // Сервис аутентификации и управления паролями (соль + SHA-256 + защита от подбора).
    class AuthService {
    public:
        AuthService(storage::Database& db, Subject& events) : db_(db), events_(events) {}
        std::shared_ptr<model::User> login(const std::string& login, const std::string& password);
        void changePassword(model::User& user, const std::string& oldPassword, const std::string& newPassword);
        void setPassword(model::User& user, const std::string& newPassword, bool mustChange);
        static std::string generateSalt();
        static std::string hashPassword(const std::string& salt, const std::string& password);
    private:
        storage::Database& db_;
        Subject& events_;
    };

    // Сервис работы со справочниками (банки, клиенты, счета, привязки, пользователи).
    class DirectoryService {
    public:
        DirectoryService(storage::Database& db, Subject& events, AuthService& auth)
            : db_(db), events_(events), auth_(auth) {
        }

        std::shared_ptr<model::Bank> addBank(const std::string& code, const std::string& name);
        void renameBank(int id, const std::string& newName);
        void setBankStatus(int id, model::BankStatus status);
        void removeBank(int id);

        std::shared_ptr<model::Client> addClient(int bankId, const std::string& fullName, const std::string& phone);
        void editClient(int id, const std::string& fullName, const std::string& phone);
        void setClientStatus(int id, model::UserStatus status);
        void removeClient(int id);

        std::shared_ptr<model::Account> openAccount(int clientId, model::AccountType type);
        void setAccountStatus(const std::string& number, model::AccountStatus status);
        void closeAccount(const std::string& number);
        void removeAccount(const std::string& number);

        std::shared_ptr<model::PhoneBinding> addBinding(const std::string& phone, const std::string& accountNumber);
        void removeBinding(const std::string& phone);

        std::shared_ptr<model::User> addUser(model::Role role, const std::string& login,
            const std::string& password, int linkedId, bool mustChange = false);
        void editUser(const std::string& login, const std::string& newLogin, int newLinkedId);
        void setUserStatus(const std::string& login, model::UserStatus status);
        void resetPassword(const std::string& login, const std::string& newPassword);
        void removeUser(const std::string& login, const std::string& actorLogin);
    private:
        void log(const std::string& text) const { events_.emit(EventType::DataChange, text); }
        storage::Database& db_;
        Subject& events_;
        AuthService& auth_;
    };

    // Стратегия расчёта комиссии за перевод (паттерн «Стратегия»).
    class FeeStrategy {
    public:
        virtual ~FeeStrategy() = default;
        virtual model::Money calculate(model::Money amount, const model::Account& from, bool interbank) const = 0;
        virtual std::string describe() const = 0;
    };

    class NoFee : public FeeStrategy {
    public:
        model::Money calculate(model::Money, const model::Account&, bool) const override { return model::Money(0); }
        std::string describe() const override { return "Без комиссии"; }
    };

    class FixedFee : public FeeStrategy {
    public:
        explicit FixedFee(model::Money fee) : fee_(fee) {}
        model::Money calculate(model::Money amount, const model::Account& from, bool interbank) const override;
        std::string describe() const override;
    private:
        model::Money fee_;
    };

    class PercentFee : public FeeStrategy {
    public:
        PercentFee(double percent, model::Money minFee, model::Money maxFee)
            : percent_(percent), min_(minFee), max_(maxFee) {
        }
        model::Money calculate(model::Money amount, const model::Account& from, bool interbank) const override;
        std::string describe() const override;
    private:
        double percent_;
        model::Money min_;
        model::Money max_;
    };

    class FeeStrategyFactory {
    public:
        static std::unique_ptr<FeeStrategy> create(const model::Settings& s);
    };

    enum class SortKey { Date, Amount, Status, Kind, Id };
    std::string toRu(SortKey k);

    // Критерии фильтрации журнала операций.
    struct TxFilter {
        bool hasStatus = false;
        model::TxStatus status = model::TxStatus::Done;
        bool hasKind = false;
        model::TxKind kind = model::TxKind::PhoneTransfer;
        bool hasFrom = false;
        std::time_t from = 0;
        bool hasTo = false;
        std::time_t to = 0;
        bool hasMinAmount = false;
        model::Money minAmount{};
        bool hasMaxAmount = false;
        model::Money maxAmount{};
        bool hasBankId = false;
        int bankId = 0;

        bool empty() const {
            return !hasStatus && !hasKind && !hasFrom && !hasTo && !hasMinAmount && !hasMaxAmount && !hasBankId;
        }
        std::string describe() const;
    };

    // Поиск, фильтрация и сортировка операций журнала.
    class JournalQuery {
    public:
        using TxList = storage::Database::TxList;
        static TxList filter(const TxList& src, const TxFilter& f, const storage::Database& db);
        static TxList search(const TxList& src, const std::string& text, const storage::Database& db);
        static void sortBy(TxList& list, SortKey key, bool ascending);
        static std::string searchableText(const model::Transaction& tx, const storage::Database& db);
    };

    // Контекст проверки перевода и звено цепочки правил (паттерн «Цепочка обязанностей»).
    struct TransferContext {
        const model::Account& from;
        const model::Account& to;
        model::Money amount;
        model::Money fee;
        const model::Settings& settings;
        model::Money spentToday;
        int recentOps;
    };

    class Rule {
    public:
        virtual ~Rule() = default;
        Rule* setNext(std::unique_ptr<Rule> next) {
            next_ = std::move(next);
            return next_.get();
        }
        void handle(const TransferContext& ctx) const {
            check(ctx);
            if (next_) next_->handle(ctx);
        }
    protected:
        virtual void check(const TransferContext& ctx) const = 0;
    private:
        std::unique_ptr<Rule> next_;
    };

    class AccountStatusRule : public Rule { protected: void check(const TransferContext&) const override; };
    class DifferentAccountsRule : public Rule { protected: void check(const TransferContext&) const override; };
    class AmountRule : public Rule { protected: void check(const TransferContext&) const override; };
    class SingleLimitRule : public Rule { protected: void check(const TransferContext&) const override; };
    class DailyLimitRule : public Rule { protected: void check(const TransferContext&) const override; };
    class AntiFraudRule : public Rule { protected: void check(const TransferContext&) const override; };
    class FundsRule : public Rule { protected: void check(const TransferContext&) const override; };

    class RuleChainBuilder {
    public:
        static std::unique_ptr<Rule> build();
    };

    struct RecipientInfo {
        std::string accountNumber;
        int bankId = 0;
        std::string bankName;
        std::string maskedOwner;
        std::string phone;
    };

    class PaymentCenter;

    // Генератор демонстрационных данных для первого запуска.
    class DemoData {
    public:
        static std::vector<std::string> seed(PaymentCenter& pc);
    };

    // Главный координатор платежей и сервисов системы (паттерн «Одиночка»).
    class PaymentCenter {
    public:
        static PaymentCenter& instance();
        PaymentCenter(const PaymentCenter&) = delete;
        PaymentCenter& operator=(const PaymentCenter&) = delete;

        bool initialize(const std::filesystem::path& baseDir);
        storage::Database& db() { return *db_; }
        const storage::Database& db() const { return *db_; }
        Subject& events() { return events_; }
        AuthService& auth() { return *auth_; }
        DirectoryService& directory() { return *dir_; }
        AuditObserver& audit() { return *audit_; }
        const std::filesystem::path& reportsDir() const { return reportsDir_; }
        const FeeStrategy& feeStrategy() const { return *fee_; }
        void reloadStrategy();

        RecipientInfo resolvePhone(const std::string& phone) const;
        RecipientInfo resolveAccount(const std::string& number) const;
        model::Money quoteFee(const model::Account& from, const model::Account& to, model::Money amount) const;

        std::shared_ptr<model::Transaction> transferByPhone(const model::User& actor, const std::string& fromNumber,
            const std::string& phone, model::Money amount, const std::string& comment);
        std::shared_ptr<model::Transaction> transferByAccount(const model::User& actor, const std::string& fromNumber,
            const std::string& toNumber, model::Money amount, const std::string& comment);
        std::shared_ptr<model::Transaction> cash(const model::User& actor, const std::string& number,
            model::Money amount, bool deposit);
    private:
        PaymentCenter() = default;
        std::shared_ptr<model::Transaction> execute(const model::User& actor,
            const std::shared_ptr<model::Transfer>& tx,
            const std::function<std::shared_ptr<model::Account>()>& resolveTo);
        void requireBankConnected(int bankId) const;
        void finalize(const std::shared_ptr<model::Transfer>& tx);
        static void validateComment(const std::string& comment);

        std::unique_ptr<storage::Database> db_;
        Subject events_;
        std::unique_ptr<AuthService> auth_;
        std::unique_ptr<DirectoryService> dir_;
        std::shared_ptr<AuditObserver> audit_;
        std::unique_ptr<FeeStrategy> fee_;
        std::unique_ptr<Rule> chain_;
        std::filesystem::path reportsDir_;
    };

    // Формирование текстовых отчётов (выписка, отчёт банка, сводка, журнал) и сохранение в файл.
    class ReportService {
    public:
        using TxList = storage::Database::TxList;
        static std::string accountStatement(const storage::Database& db, const std::string& accountNumber,
            std::time_t from, std::time_t to);
        static std::string bankReport(const storage::Database& db, int bankId, std::time_t from, std::time_t to);
        static std::string systemSummary(const storage::Database& db, std::time_t from, std::time_t to);
        static std::string journalReport(const storage::Database& db, const TxList& list, const std::string& title,
            const std::string& filterDescription);
        static util::Table journalTable(const storage::Database& db, const TxList& list);
        static std::string accountLabel(const storage::Database& db, const std::string& number);
        static std::filesystem::path save(const std::filesystem::path& dir, const std::string& baseName,
            const std::string& content);
    };
} // namespace sbp::service