#pragma once
#include <cctype>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "exc.h"
#include "model.h"
#include "service.h"
#include "storage.h"
#include "util.h"

namespace sbp::ui {
    class App;

    // Базовый интерфейс команды меню (паттерн «Команда»).
    class Command {
    public:
        virtual ~Command() = default;
        virtual std::string title() const = 0;
        virtual void execute() = 0;
    };

    // Обёртка над функцией/лямбдой для пунктов меню.
    class FunctionCommand : public Command {
    public:
        FunctionCommand(const std::string& title, std::function<void()> fn)
            : title_(title), fn_(fn) {
        }
        std::string title() const override { return title_; }
        void execute() override { fn_(); }
    private:
        std::string title_;
        std::function<void()> fn_;
    };

    // Консольное меню с обработкой ошибок и повторным запросом при неверном выборе.
    class Menu {
    public:
        explicit Menu(const std::string& title, const std::string& exitLabel = "Назад")
            : title_(title), exitLabel_(exitLabel) {
        }

        Menu& add(const std::string& title, std::function<void()> fn) {
            items_.push_back(std::unique_ptr<Command>(new FunctionCommand(title, fn)));
            return *this;
        }

        Menu& setSubtitle(std::function<std::string()> f) { subtitle_ = f; return *this; }
        void run();
    private:
        std::string title_;
        std::string exitLabel_;
        std::function<std::string()> subtitle_;
        std::vector<std::unique_ptr<Command>> items_;
    };

    // Фабрика главного меню в зависимости от роли пользователя.
    class MenuFactory {
    public:
        static Menu create(App& app, model::Role role);
    };

    namespace in {
        std::string line(const std::string& prompt);
        void pause();

        // Шаблонная функция безопасного ввода: повторяет запрос при ошибке парсинга/проверки.
        template <class T, class Parse>
        bool askValue(const std::string& prompt, T& out, Parse parse) {
            for (;;) {
                const std::string s = util::trim(line(prompt + " (Enter — отмена): "));
                if (s.empty()) return false;
                try {
                    out = parse(s);
                    return true;
                }
                catch (const exc::BankingException& e) {
                    util::console::error(e.what());
                }
            }
        }

        bool askText(const std::string& prompt, std::size_t minLen, std::size_t maxLen, std::string& out);
        bool askFullName(const std::string& prompt, std::string& out);
        bool askLogin(const std::string& prompt, std::string& out);
        bool askBankCode(const std::string& prompt, std::string& out);
        bool askPhone(const std::string& prompt, std::string& out);
        bool askIban(const std::string& prompt, std::string& out);
        bool askMoney(const std::string& prompt, model::Money& out, bool positiveOnly = true);
        bool askInt(const std::string& prompt, int minV, int maxV, int& out);
        bool askDouble(const std::string& prompt, double minV, double maxV, double& out);
        bool askDate(const std::string& prompt, std::time_t& out);
        std::string askOptional(const std::string& prompt);
        std::string askOptionalPhone(const std::string& prompt);
        bool askYesNo(const std::string& prompt);
        bool askNewPassword(const std::string& prompt, std::string& out);
        bool pick(const std::string& title, const std::vector<std::string>& options, int& selectedIndex);
    } // namespace in

    namespace views {
        util::Table banks(const storage::Database& db, const std::vector<std::shared_ptr<model::Bank>>& v);
        util::Table clients(const storage::Database& db, const std::vector<std::shared_ptr<model::Client>>& v);
        util::Table accounts(const storage::Database& db, const std::vector<std::shared_ptr<model::Account>>& v);
        util::Table bindings(const storage::Database& db, const std::vector<std::shared_ptr<model::PhoneBinding>>& v);
        util::Table users(const storage::Database& db, const std::vector<std::shared_ptr<model::User>>& v);
        std::string accountLine(const storage::Database& db, const model::Account& a);
        std::string receipt(const storage::Database& db, const model::Transaction& tx);
    } // namespace views

    // Главный контроллер пользовательского интерфейса для всех ролей.
    class App {
    public:
        using TxList = storage::Database::TxList;
        using AccountPtr = std::shared_ptr<model::Account>;
        using ClientPtr = std::shared_ptr<model::Client>;

        explicit App(service::PaymentCenter& pc) : pc_(pc) {}
        int run();

        void changePassword();
        void showJournal(TxList base, const std::string& title);
        bool askPeriod(std::time_t& fromOut, std::time_t& toOut);
        void offerSave(const std::string& baseName, const std::string& content);
        std::string whoAmI() const;

        void clientAccounts();
        void clientTransfer(bool byPhone);
        void clientHistory();
        void clientStatement();
        void clientBindings();

        void opClients();
        void opAccounts();
        void opBindings();
        void opJournal();
        void opReport();

        void adminBanks();
        void adminUsers();
        void adminData();
        void adminJournal();
        void adminSummary();
        void adminSettings();
        void adminBackup();
        void adminAudit();

        void listClients(bool filterByBank, int bankId);
        void listAccounts(bool filterByBank, int bankId);
    private:
        void doLogin();
        storage::Database& db() const { return pc_.db(); }
        int myBankId() const { return user_->linkedId(); }
        ClientPtr myClient() const;
        std::vector<AccountPtr> myAccounts(bool onlyOpen) const;
        std::vector<ClientPtr> bankClients() const;
        std::vector<AccountPtr> bankAccounts() const;
        AccountPtr chooseAccount(const std::vector<AccountPtr>& list, const std::string& title);
        ClientPtr chooseClient(const std::vector<ClientPtr>& list, const std::string& title);

        std::shared_ptr<model::User> user_;
        service::PaymentCenter& pc_;
    };
} // namespace sbp::ui