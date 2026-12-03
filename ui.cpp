#include "ui.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

namespace sbp::ui {
    using namespace sbp::exc;
    using namespace sbp::model;
    using namespace sbp::service;
    using util::console::Color;
    namespace con = util::console;

    // Запускает бесконечный цикл меню с обработкой выбора и ошибок.
    void Menu::run() {
        for (;;) {
            con::title(title_);
            if (subtitle_) std::cout << con::paint(subtitle_(), Color::Gray) << '\n';
            std::cout << '\n';
            for (std::size_t i = 0; i < items_.size(); ++i) {
                std::cout << "  " << con::paint(std::to_string(i + 1) + ".", Color::Cyan) << " "
                    << items_[i]->title() << '\n';
            }
            std::cout << "  " << con::paint("0.", Color::Cyan) << " " << exitLabel_ << "\n\n";
            const std::string s = util::trim(in::line("Ваш выбор: "));
            if (s == "0") return;
            int n = 0;
            try { n = util::parseInt(s, "пункт меню"); }
            catch (const exc::BankingException&) { n = -1; }
            if (n < 1 || n > static_cast<int>(items_.size())) {
                con::warn("Нет такого пункта. Введите число от 0 до " + std::to_string(items_.size()));
                continue;
            }
            try {
                items_[static_cast<std::size_t>(n - 1)]->execute();
            }
            catch (const exc::ExitSignal&) {
                throw;
            }
            catch (const exc::BankingException& e) {
                con::error(e.what());
            }
            catch (const std::exception& e) {
                con::error(std::string("Непредвиденная ошибка: ") + e.what());
            }
        }
    }

    // Формирует главное меню под конкретную роль пользователя.
    Menu MenuFactory::create(App& app, Role role) {
        Menu m(std::string("Главное меню — ") + toRu(role), "Выйти из учётной записи");
        m.setSubtitle([&app] { return app.whoAmI(); });
        switch (role) {
        case Role::Client:
            m.add("Мои счета и балансы", [&app] { app.clientAccounts(); })
                .add("Перевод по номеру телефона", [&app] { app.clientTransfer(true); })
                .add("Перевод по номеру счёта", [&app] { app.clientTransfer(false); })
                .add("История операций (поиск, фильтры, сортировка)", [&app] { app.clientHistory(); })
                .add("Выписка по счёту за период", [&app] { app.clientStatement(); })
                .add("Мои номера телефонов (привязки к счетам)", [&app] { app.clientBindings(); })
                .add("Сменить пароль", [&app] { app.changePassword(); });
            break;
        case Role::Operator:
            m.add("Клиенты банка", [&app] { app.opClients(); })
                .add("Счета и кассовые операции", [&app] { app.opAccounts(); })
                .add("Привязки телефонов", [&app] { app.opBindings(); })
                .add("Журнал операций банка", [&app] { app.opJournal(); })
                .add("Отчёт об операциях банка", [&app] { app.opReport(); })
                .add("Сменить пароль", [&app] { app.changePassword(); });
            break;
        case Role::Admin:
            m.add("Банки-участники", [&app] { app.adminBanks(); })
                .add("Пользователи системы", [&app] { app.adminUsers(); })
                .add("Просмотр данных (клиенты, счета, привязки)", [&app] { app.adminData(); })
                .add("Журнал операций платёжной системы", [&app] { app.adminJournal(); })
                .add("Сводный отчёт платёжной системы", [&app] { app.adminSummary(); })
                .add("Настройки: лимиты, тарифы, безопасность", [&app] { app.adminSettings(); })
                .add("Резервное копирование и восстановление", [&app] { app.adminBackup(); })
                .add("Журнал аудита", [&app] { app.adminAudit(); })
                .add("Сменить пароль", [&app] { app.changePassword(); });
            break;
        }
        return m;
    }

    namespace in {
        // Выводит приглашение и считывает строку из стандартного ввода.
        std::string line(const std::string& prompt) {
            std::cout << con::paint(prompt, Color::Yellow) << std::flush;
            std::string s;
            if (!std::getline(std::cin, s)) throw exc::ExitSignal("Ввод данных завершён.");
            if (!s.empty() && s.back() == '\r') s.pop_back();
            return s;
        }

        // Ожидает нажатия Enter для продолжения работы.
        void pause() { line("\nНажмите Enter, чтобы продолжить..."); }

        // Запрашивает текст заданной длины в символах UTF-8.
        bool askText(const std::string& prompt, std::size_t minLen, std::size_t maxLen, std::string& out) {
            return askValue(prompt, out, [=](const std::string& s) {
                const std::size_t n = util::utf8Length(s);
                if (n < minLen || n > maxLen) {
                    throw exc::DataError("Длина должна быть от " + std::to_string(minLen) + " до " + std::to_string(maxLen) + " символов");
                }
                return s;
                });
        }

        // Запрашивает и проверяет ФИО.
        bool askFullName(const std::string& prompt, std::string& out) {
            return askValue(prompt, out, [](const std::string& s) {
                if (!util::isValidFullName(s)) {
                    throw exc::DataError("ФИО: минимум два слова (буквы, пробел, дефис), 5–60 символов");
                }
                return s;
                });
        }

        // Запрашивает и проверяет логин.
        bool askLogin(const std::string& prompt, std::string& out) {
            return askValue(prompt, out, [](const std::string& s) {
                if (!util::isValidLogin(s)) {
                    throw exc::DataError("Логин: 3–20 символов, латиница, цифры, «_», первая — буква");
                }
                return s;
                });
        }

        // Запрашивает и нормализует 4-буквенный код банка.
        bool askBankCode(const std::string& prompt, std::string& out) {
            return askValue(prompt, out, [](const std::string& s) {
                std::string u = s;
                for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (!util::isValidBankCode(u)) throw exc::DataError("Код банка — ровно 4 латинские буквы");
                return u;
                });
        }

        // Запрашивает и нормализует номер телефона.
        bool askPhone(const std::string& prompt, std::string& out) {
            return askValue(prompt, out, [](const std::string& s) {
                const std::string p = util::normalizePhone(s);
                if (p.empty()) {
                    throw exc::DataError("Некорректный номер. Пример: +375 29 123-45-67 (коды 25, 29, 33, 44)");
                }
                return p;
                });
        }

        // Запрашивает и проверяет номер счёта формата IBAN.
        bool askIban(const std::string& prompt, std::string& out) {
            return askValue(prompt, out, [](const std::string& s) {
                std::string u;
                for (char c : s) if (c != ' ') u += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (!util::isValidIban(u)) throw exc::DataError("Некорректный номер счёта (28 символов, начинается с BY)");
                return u;
                });
        }

        // Запрашивает денежную сумму.
        bool askMoney(const std::string& prompt, Money& out, bool positiveOnly) {
            return askValue(prompt, out, [=](const std::string& s) {
                Money m = Money::parse(s);
                if (positiveOnly && m <= Money(0)) throw exc::DataError("Сумма должна быть больше нуля");
                return m;
                });
        }

        // Запрашивает целое число в заданных границах.
        bool askInt(const std::string& prompt, int minV, int maxV, int& out) {
            return askValue(prompt, out, [=](const std::string& s) {
                const int v = util::parseInt(s, "число");
                if (v < minV || v > maxV) {
                    throw exc::DataError("Введите число от " + std::to_string(minV) + " до " + std::to_string(maxV));
                }
                return v;
                });
        }

        // Запрашивает вещественное число в заданных границах.
        bool askDouble(const std::string& prompt, double minV, double maxV, double& out) {
            return askValue(prompt, out, [=](const std::string& s) {
                const double v = util::parseDouble(s, "число");
                if (v < minV || v > maxV) throw exc::DataError("Допустимый диапазон значений вне границ");
                return v;
                });
        }

        // Запрашивает дату в формате ДД.ММ.ГГГГ.
        bool askDate(const std::string& prompt, std::time_t& out) {
            return askValue(prompt + " ДД.ММ.ГГГГ", out, [](const std::string& s) {
                std::time_t d = 0;
                if (!util::tryParseDate(s, d)) {
                    throw exc::DataError("Неверная дата. Формат: ДД.ММ.ГГГГ (например, 25.11.2026)");
                }
                return d;
                });
        }

        // Считывает необязательную строку без проверки пустого значения.
        std::string askOptional(const std::string& prompt) { return util::trim(line(prompt)); }

        // Запрашивает необязательный телефон: пустой ввод пропускается, некорректный повторяется.
        std::string askOptionalPhone(const std::string& prompt) {
            for (;;) {
                const std::string s = askOptional(prompt);
                if (s.empty()) return "";
                const std::string p = util::normalizePhone(s);
                if (!p.empty()) return p;
                con::error("Некорректный номер. Пример: +375 29 123-45-67 (или оставьте поле пустым)");
            }
        }

        // Запрашивает подтверждение «д/н».
        bool askYesNo(const std::string& prompt) {
            for (;;) {
                const std::string s = util::toLowerUtf8(util::trim(line(prompt + " (д/н): ")));
                if (s == "д" || s == "да" || s == "y" || s == "yes") return true;
                if (s.empty() || s == "н" || s == "нет" || s == "n" || s == "no") return false;
                con::warn("Введите «д» или «н»");
            }
        }

        // Запрашивает новый пароль с проверкой сложности и повторным вводом.
        bool askNewPassword(const std::string& prompt, std::string& out) {
            for (;;) {
                const std::string p1 = con::readHidden(prompt + " (Enter — отмена): ");
                if (p1.empty()) return false;
                std::string why;
                if (!util::isStrongPassword(p1, &why)) { con::error(why); continue; }
                const std::string p2 = con::readHidden("Повторите пароль: ");
                if (p1 != p2) { con::error("Пароли не совпадают"); continue; }
                out = p1;
                return true;
            }
        }

        // Выводит пронумерованный список вариантов и возвращает выбранный индекс (0..n-1).
        bool pick(const std::string& title, const std::vector<std::string>& options, int& selectedIndex) {
            if (options.empty()) return false;
            con::section(title);
            for (std::size_t i = 0; i < options.size(); ++i) {
                std::cout << "  " << con::paint(std::to_string(i + 1) + ".", Color::Cyan) << " " << options[i] << '\n';
            }
            std::cout << "  " << con::paint("0.", Color::Cyan) << " Отмена\n";
            int n = 0;
            const bool okPick = askValue("Выбор", n, [&](const std::string& s) {
                const int v = util::parseInt(s, "пункт");
                if (v < 0 || v > static_cast<int>(options.size())) {
                    throw exc::DataError("Выберите пункт от 0 до " + std::to_string(options.size()));
                }
                return v;
                });
            if (!okPick || n == 0) return false;
            selectedIndex = n - 1;
            return true;
        }
    } // namespace in

    namespace views {
        // Формирует таблицу банков-участников.
        util::Table banks(const storage::Database& db, const std::vector<std::shared_ptr<Bank>>& v) {
            util::Table t({ "ID", "Код", "Название", "Статус", "Клиентов", "Счетов" });
            t.setAlign(0, util::Table::Align::Right);
            t.setAlign(4, util::Table::Align::Right);
            t.setAlign(5, util::Table::Align::Right);
            for (const auto& b : v) {
                const int id = b->id();
                t.addRow({
                    std::to_string(id), b->code(), b->name(), toRu(b->status()),
                    std::to_string(db.clients.count([&](const Client& c) { return c.bankId() == id; })),
                    std::to_string(db.accounts.count([&](const Account& a) { return a.bankId() == id; }))
                    });
            }
            return t;
        }

        // Формирует таблицу клиентов.
        util::Table clients(const storage::Database& db, const std::vector<std::shared_ptr<Client>>& v) {
            util::Table t({ "ID", "ФИО", "Банк", "Телефон", "Статус", "Счетов" });
            t.setAlign(0, util::Table::Align::Right);
            t.setAlign(5, util::Table::Align::Right);
            for (const auto& c : v) {
                t.addRow({
                    std::to_string(c->id()), c->fullName(), db.bankName(c->bankId()),
                    c->phone().empty() ? std::string("—") : c->phone(), toRu(c->status()),
                    std::to_string(db.accountsOfClient(c->id()).size())
                    });
            }
            return t;
        }

        // Формирует таблицу банковских счетов.
        util::Table accounts(const storage::Database& db, const std::vector<std::shared_ptr<Account>>& v) {
            util::Table t({ "Номер счёта", "Тип", "Владелец", "Банк", "Баланс", "Доступно", "Статус" });
            t.setAlign(4, util::Table::Align::Right);
            t.setAlign(5, util::Table::Align::Right);
            for (const auto& a : v) {
                t.addRow({
                    a->number(), a->typeTitle(), util::shortName(db.ownerName(a->number())), db.bankName(a->bankId()),
                    a->balance().str(), a->availableBalance().str(), toRu(a->status())
                    });
            }
            return t;
        }

        // Формирует таблицу привязок номеров телефонов к счетам.
        util::Table bindings(const storage::Database& db, const std::vector<std::shared_ptr<PhoneBinding>>& v) {
            util::Table t({ "Телефон", "Банк", "Счёт", "Владелец" });
            for (const auto& b : v) {
                t.addRow({
                    b->phone(), db.bankName(b->bankId()), b->accountNumber(),
                    util::shortName(db.ownerName(b->accountNumber()))
                    });
            }
            return t;
        }

        // Формирует таблицу пользователей системы.
        util::Table users(const storage::Database& db, const std::vector<std::shared_ptr<User>>& v) {
            util::Table t({ "ID", "Логин", "Роль", "Привязка", "Статус", "Неудачных входов" });
            t.setAlign(0, util::Table::Align::Right);
            t.setAlign(5, util::Table::Align::Right);
            for (const auto& u : v) {
                std::string link = "—";
                if (u->role() == Role::Client) {
                    auto c = db.clients.find(u->linkedId());
                    link = c ? c->fullName() : std::string("?");
                }
                if (u->role() == Role::Operator) link = db.bankName(u->linkedId());
                t.addRow({
                    std::to_string(u->id()), u->login(), u->roleTitle(), link, toRu(u->status()),
                    std::to_string(u->failedAttempts())
                    });
            }
            return t;
        }

        // Формирует краткую строку описания счёта для списков выбора.
        std::string accountLine(const storage::Database& db, const Account& a) {
            return a.number() + "  " + a.typeTitle() + "  " + a.balance().str() + " BYN  [" +
                toRu(a.status()) + "]  " + db.bankName(a.bankId());
        }

        // Формирует оформленный чек операции в рамке.
        std::string receipt(const storage::Database& db, const Transaction& tx) {
            std::vector<std::pair<std::string, std::string>> rows;
            auto party = [&](const std::string& number, bool mask) -> std::string {
                if (number.empty()) return "—";
                auto acc = db.accounts.find(number);
                const std::string owner = db.ownerName(number);
                return (mask ? util::maskedName(owner) : util::shortName(owner)) + ", " + number +
                    (acc ? " (" + db.bankName(acc->bankId()) + ")" : std::string(""));
                };
            rows.push_back({ "Дата", util::formatDateTime(tx.time()) });
            rows.push_back({ "Операция", tx.details() });
            rows.push_back({ "Статус", toRu(tx.status()) });
            if (tx.kind() != TxKind::CashDeposit) rows.push_back({ "Отправитель", party(tx.fromNumber(), false) });
            if (tx.kind() != TxKind::CashWithdrawal) rows.push_back({ "Получатель", party(tx.toNumber(), true) });
            rows.push_back({ "Сумма", tx.amount().str() + " BYN" });
            rows.push_back({ "Комиссия", tx.fee().str() + " BYN" });
            rows.push_back({ "Итого списано", tx.totalDebit().str() + " BYN" });
            if (!tx.comment().empty()) rows.push_back({ "Комментарий", tx.comment() });
            if (!tx.reason().empty()) rows.push_back({ "Причина отказа", tx.reason() });

            const std::string head = "ЧЕК ОПЕРАЦИИ № " + std::to_string(tx.id());
            std::size_t w = util::utf8Length(head);
            for (const auto& r : rows) w = std::max(w, 16 + util::utf8Length(r.second));

            std::ostringstream o;
            o << "┌" << util::repeat("─", w + 2) << "┐\n"
                << "│ " << util::center(head, w) << " │\n"
                << "├" << util::repeat("─", w + 2) << "┤\n";
            for (const auto& r : rows) {
                o << "│ " << util::padRight(util::padRight(r.first, 16) + r.second, w) << " │\n";
            }
            o << "└" << util::repeat("─", w + 2) << "┘\n";
            return o.str();
        }
    } // namespace views

    // Запускает стартовое меню приложения.
    int App::run() {
        Menu start("Система быстрых платежей — межбанковские переводы", "Выход из программы");
        start.add("Войти в систему", [this] { doLogin(); })
            .add("О программе", [] {
            con::section("О программе");
            std::cout << "  Учебная модель системы быстрых платежей (аналог СБП).\n"
                "  Перевод между банками по номеру телефона или номеру счёта,\n"
                "  три роли: клиент, оператор банка, администратор платёжной системы.\n"
                "  Данные хранятся в каталоге data рядом с программой.\n";
                });
        start.run();
        con::info("До свидания!");
        return 0;
    }

    // Выполняет вход в учётную запись, принудительную смену пароля и запуск меню роли.
    void App::doLogin() {
        con::section("Вход в систему");
        const std::string login = util::trim(in::line("Логин (Enter — отмена): "));
        if (login.empty()) return;
        const std::string password = con::readHidden("Пароль: ");
        user_ = pc_.auth().login(login, password);
        con::ok("Добро пожаловать, " + user_->login() + "! Роль: " + user_->roleTitle());
        try {
            if (user_->mustChangePassword()) {
                con::warn("Необходимо сменить пароль, выданный администратором.");
                for (;;) {
                    changePassword();
                    if (!user_->mustChangePassword()) break;
                    con::warn("Продолжить работу можно только после смены пароля.");
                    if (!in::askYesNo("Повторить смену пароля? («н» — выйти из учётной записи)")) {
                        throw exc::ExitSignal("Выход из учётной записи");
                    }
                }
            }
            MenuFactory::create(*this, user_->role()).run();
        }
        catch (const exc::ExitSignal&) {
            con::warn("Сеанс завершён.");
        }
        pc_.events().emit(EventType::Login, "Выход из системы");
        pc_.events().setActor("");
        user_.reset();
    }

    // Формирует строку с информацией о текущем пользователе.
    std::string App::whoAmI() const {
        std::string s = "Пользователь: " + user_->login();
        if (user_->role() == Role::Client) {
            if (auto c = myClient()) s += " — " + c->fullName() + ", " + db().bankName(c->bankId());
        }
        if (user_->role() == Role::Operator) s += " — " + db().bankName(user_->linkedId());
        return s;
    }

    // Вызывает диалог смены пароля текущего пользователя.
    void App::changePassword() {
        con::section("Смена пароля");
        const std::string oldPw = con::readHidden("Текущий пароль (Enter — отмена): ");
        if (oldPw.empty()) return;
        std::string np;
        if (!in::askNewPassword("Новый пароль", np)) return;
        pc_.auth().changePassword(*user_, oldPw, np);
        con::ok("Пароль успешно изменён");
    }

    // Возвращает профиль клиента для текущей учётной записи клиента.
    App::ClientPtr App::myClient() const { return pc_.db().clients.find(user_->linkedId()); }

    // Возвращает счета текущего клиента (все или только открытые).
    std::vector<App::AccountPtr> App::myAccounts(bool onlyOpen) const {
        const int cid = user_->linkedId();
        return pc_.db().accounts.filter([&](const Account& a) { return a.clientId() == cid && (!onlyOpen || a.isOpen()); });
    }

    // Возвращает клиентов банка текущего оператора.
    std::vector<App::ClientPtr> App::bankClients() const {
        const int b = user_->linkedId();
        return pc_.db().clients.filter([&](const Client& c) { return c.bankId() == b; });
    }

    // Возвращает счета банка текущего оператора.
    std::vector<App::AccountPtr> App::bankAccounts() const {
        const int b = user_->linkedId();
        return pc_.db().accounts.filter([&](const Account& a) { return a.bankId() == b; });
    }

    // Предлагает выбрать счёт из списка.
    App::AccountPtr App::chooseAccount(const std::vector<AccountPtr>& list, const std::string& title) {
        std::vector<std::string> opts;
        for (const auto& a : list) opts.push_back(views::accountLine(db(), *a));
        int idx = 0;
        return in::pick(title, opts, idx) ? list[static_cast<std::size_t>(idx)] : nullptr;
    }

    // Предлагает выбрать клиента из списка.
    App::ClientPtr App::chooseClient(const std::vector<ClientPtr>& list, const std::string& title) {
        std::vector<std::string> opts;
        for (const auto& c : list) {
            opts.push_back(c->fullName() + "  (" + toRu(c->status()) + ", " + db().bankName(c->bankId()) + ")");
        }
        int idx = 0;
        return in::pick(title, opts, idx) ? list[static_cast<std::size_t>(idx)] : nullptr;
    }

    // Запрашивает предустановленный или произвольный период дат для отчёта/фильтра.
    bool App::askPeriod(std::time_t& fromOut, std::time_t& toOut) {
        int idx = 0;
        if (!in::pick("Период отчёта", { "Сегодня", "Последние 7 дней", "Последние 30 дней", "Весь период", "Произвольный период" }, idx)) {
            return false;
        }
        const std::time_t now = util::now();
        const std::time_t today = util::startOfDay(now);
        const std::time_t endOfToday = today + 86399;
        switch (idx) {
        case 0: fromOut = today; toOut = endOfToday; return true;
        case 1: fromOut = today - 6 * 86400; toOut = endOfToday; return true;
        case 2: fromOut = today - 29 * 86400; toOut = endOfToday; return true;
        case 3: fromOut = std::time_t(0); toOut = endOfToday; return true;
        default: break;
        }
        for (;;) {
            std::time_t f = 0, t = 0;
            if (!in::askDate("Начало периода", f)) return false;
            if (!in::askDate("Конец периода", t)) return false;
            if (t < f) { con::error("Конец периода раньше начала. Повторите ввод."); continue; }
            fromOut = f;
            toOut = t + 86399;
            return true;
        }
    }

    // Предлагает сохранить сформированный отчёт в текстовый файл.
    void App::offerSave(const std::string& baseName, const std::string& content) {
        if (!in::askYesNo("Сохранить отчёт в текстовый файл?")) return;
        const auto path = ReportService::save(pc_.reportsDir(), baseName, content);
        con::ok("Отчёт сохранён: " + path.string());
    }

    namespace {
        // Запрашивает необязательную денежную сумму для фильтрации.
        bool askOptionalMoney(const std::string& prompt, Money& out) {
            for (;;) {
                const std::string s = in::askOptional(prompt + " (Enter — без ограничения): ");
                if (s.empty()) return false;
                try {
                    out = Money::parse(s);
                    return true;
                }
                catch (const exc::BankingException& e) {
                    con::error(e.what());
                }
            }
        }
    } // namespace

    // Открывает интерактивный просмотр журнала с поиском, фильтрацией, сортировкой и чеком.
    void App::showJournal(TxList base, const std::string& title) {
        TxFilter filter;
        std::string text;
        SortKey key = SortKey::Date;
        bool asc = false;
        for (;;) {
            TxList cur = JournalQuery::filter(base, filter, db());
            cur = JournalQuery::search(cur, text, db());
            JournalQuery::sortBy(cur, key, asc);

            con::title(title);
            std::cout << con::paint("Фильтр: ", Color::Gray) << filter.describe()
                << (text.empty() ? std::string("") : "; поиск: «" + text + "»") << '\n'
                << con::paint("Сортировка: ", Color::Gray) << toRu(key) << (asc ? " ↑" : " ↓") << "\n\n";

            constexpr std::size_t kMaxRows = 60;
            const std::size_t showCount = std::min(cur.size(), kMaxRows);
            TxList shown;
            for (std::size_t i = 0; i < showCount; ++i) shown.push_back(cur[i]);
            std::cout << ReportService::journalTable(db(), shown);
            std::cout << "Записей: " << cur.size() << " из " << base.size();
            if (cur.size() > kMaxRows) std::cout << " (показаны первые " << kMaxRows << ")";
            std::cout << '\n';

            int c = 0;
            const bool okAct = in::pick("Действие", {
                "Фильтр по статусу", "Фильтр по типу операции", "Фильтр по периоду",
                "Фильтр по сумме", "Поиск по тексту (ФИО, номер, телефон, комментарий)",
                "Сортировка", "Сбросить фильтры и поиск", "Чек операции по номеру",
                "Сохранить список в файл"
                }, c);
            if (!okAct) return;

            switch (c) {
            case 0: {
                int s = 0;
                if (in::pick("Статус", { "Выполнена", "Отклонена" }, s)) {
                    filter.hasStatus = true;
                    filter.status = (s == 0) ? TxStatus::Done : TxStatus::Rejected;
                }
                break;
            }
            case 1: {
                int k = 0;
                if (in::pick("Тип операции", {
                    toRu(TxKind::PhoneTransfer), toRu(TxKind::AccountTransfer),
                    toRu(TxKind::CashDeposit), toRu(TxKind::CashWithdrawal)
                    }, k)) {
                    filter.hasKind = true;
                    filter.kind = static_cast<TxKind>(k);
                }
                break;
            }
            case 2: {
                std::time_t pFrom = 0, pTo = 0;
                if (askPeriod(pFrom, pTo)) {
                    filter.hasFrom = true; filter.from = pFrom;
                    filter.hasTo = true; filter.to = pTo;
                }
                break;
            }
            case 3: {
                Money mn{}, mx{};
                filter.hasMinAmount = askOptionalMoney("Минимальная сумма", mn);
                if (filter.hasMinAmount) filter.minAmount = mn;
                filter.hasMaxAmount = askOptionalMoney("Максимальная сумма", mx);
                if (filter.hasMaxAmount) filter.maxAmount = mx;
                break;
            }
            case 4: text = in::askOptional("Текст для поиска (Enter — сбросить поиск): "); break;
            case 5: {
                int k = 0;
                if (!in::pick("Сортировать по", { "Дате", "Сумме", "Статусу", "Типу", "Номеру" }, k)) break;
                const SortKey keys[] = { SortKey::Date, SortKey::Amount, SortKey::Status, SortKey::Kind, SortKey::Id };
                key = keys[k];
                int d = 0;
                if (in::pick("Порядок", { "По возрастанию", "По убыванию" }, d)) asc = (d == 0);
                break;
            }
            case 6: filter = TxFilter(); text.clear(); break;
            case 7: {
                int id = 0;
                if (!in::askInt("Номер операции", 1, 2000000000, id)) break;
                auto it = std::find_if(cur.begin(), cur.end(), [&](const auto& t) { return t->id() == id; });
                if (it == cur.end()) con::warn("Операция с таким номером не найдена в текущей выборке");
                else std::cout << views::receipt(db(), **it);
                in::pause();
                break;
            }
            case 8: {
                const std::string desc = filter.describe() + (text.empty() ? std::string("") : "; поиск: " + text);
                offerSave("journal", ReportService::journalReport(db(), cur, title, desc));
                break;
            }
            default: break;
            }
        }
    }

    // Показывает счета и привязанные телефоны текущего клиента.
    void App::clientAccounts() {
        auto client = myClient();
        con::section("Мои счета");
        if (!client) { con::error("Клиент не найден"); return; }
        const auto accs = myAccounts(false);
        std::cout << views::accounts(db(), accs);
        for (const auto& a : accs) {
            const auto binds = db().bindingsOfAccount(a->number());
            if (binds.empty()) continue;
            std::string line;
            for (const auto& b : binds) line += (line.empty() ? std::string("") : ", ") + b->phone();
            std::cout << "  Номера, привязанные к …" << a->number().substr(a->number().size() - 4) << ": " << line << '\n';
        }
        if (client->status() == UserStatus::Blocked) con::warn("Ваш профиль заблокирован: переводы недоступны.");
        in::pause();
    }

    // Выполняет сценарий перевода по телефону или по номеру счёта с предпросмотром и чеком.
    void App::clientTransfer(bool byPhone) {
        con::section(byPhone ? "Перевод по номеру телефона" : "Перевод по номеру счёта");
        const auto accs = myAccounts(true);
        if (accs.empty()) { con::warn("У вас нет открытых счетов"); return; }
        auto from = chooseAccount(accs, "Выберите счёт списания");
        if (!from) return;
        con::info("Доступно для перевода: " + from->availableBalance().str() + " BYN");

        RecipientInfo info;
        if (byPhone) {
            std::string phone;
            if (!in::askPhone("Номер телефона получателя", phone)) return;
            info = pc_.resolvePhone(phone);
        }
        else {
            std::string number;
            if (!in::askIban("Номер счёта получателя", number)) return;
            info = pc_.resolveAccount(number);
        }

        auto to = db().accounts.get(info.accountNumber);
        std::cout << "\n  Получатель: " << info.maskedOwner << "\n  Банк:       " << info.bankName
            << (from->bankId() == to->bankId() ? "  (внутрибанковский перевод)" : "  (межбанковский перевод)") << "\n\n";

        Money amount{};
        if (!in::askMoney("Сумма перевода, BYN", amount)) return;
        const Money fee = pc_.quoteFee(*from, *to, amount);
        std::cout << "  Сумма:        " << amount.str() << " BYN\n"
            << "  Комиссия:     " << fee.str() << " BYN\n"
            << "  К списанию:   " << (amount + fee).str() << " BYN\n\n";

        const std::string comment = in::askOptional("Комментарий (Enter — без комментария): ");
        if (!in::askYesNo("Подтвердить перевод?")) { con::info("Перевод отменён"); return; }

        try {
            auto tx = byPhone
                ? pc_.transferByPhone(*user_, from->number(), info.phone, amount, comment)
                : pc_.transferByAccount(*user_, from->number(), info.accountNumber, amount, comment);
            con::ok("Перевод выполнен");
            std::cout << views::receipt(db(), *tx);
            con::info("Остаток на счёте: " + from->balance().str() + " BYN");
        }
        catch (const AccessError&) {
            throw;
        }
        catch (const BankingException& e) {
            con::error(std::string("Перевод отклонён: ") + e.what());
            con::info("Попытка сохранена в журнале операций со статусом «Отклонена»");
        }
        in::pause();
    }

    // Показывает историю операций по всем счетам клиента.
    void App::clientHistory() {
        TxList base;
        std::set<int> seen;
        for (const auto& a : myAccounts(false)) {
            for (const auto& tx : db().transactionsOf(a->number())) {
                if (seen.insert(tx->id()).second) base.push_back(tx);
            }
        }
        showJournal(base, "История моих операций");
    }

    // Формирует и предлагает сохранить выписку по счёту клиента.
    void App::clientStatement() {
        const auto accs = myAccounts(false);
        if (accs.empty()) { con::warn("У вас нет счетов"); return; }
        auto acc = chooseAccount(accs, "Выберите счёт");
        if (!acc) return;
        std::time_t pFrom = 0, pTo = 0;
        if (!askPeriod(pFrom, pTo)) return;
        const std::string text = ReportService::accountStatement(db(), acc->number(), pFrom, pTo);
        std::cout << '\n' << text;
        offerSave("statement", text);
    }

    // Показывает привязанные к счетам клиента номера телефонов.
    void App::clientBindings() {
        con::section("Мои номера телефонов");
        std::vector<std::shared_ptr<PhoneBinding>> list;
        for (const auto& a : myAccounts(false)) {
            for (const auto& b : db().bindingsOfAccount(a->number())) list.push_back(b);
        }
        if (list.empty()) con::info("К вашим счетам пока не привязан ни один номер телефона. Обратитесь в свой банк.");
        else std::cout << views::bindings(db(), list);
        in::pause();
    }

    // Печатает список клиентов (всех или только одного банка).
    void App::listClients(bool filterByBank, int bankId) {
        auto v = filterByBank
            ? db().clients.filter([&](const Client& c) { return c.bankId() == bankId; })
            : db().clients.all();
        std::cout << views::clients(db(), v);
    }

    // Печатает список счетов (всех или только одного банка).
    void App::listAccounts(bool filterByBank, int bankId) {
        auto v = filterByBank
            ? db().accounts.filter([&](const Account& a) { return a.bankId() == bankId; })
            : db().accounts.all();
        std::cout << views::accounts(db(), v);
    }

    // Меню управления клиентами банка для оператора.
    void App::opClients() {
        Menu m("Клиенты банка");
        m.add("Список клиентов", [this] { listClients(true, myBankId()); })
            .add("Поиск клиента", [this] {
            std::string q;
            if (!in::askText("ФИО или телефон", 1, 60, q)) return;
            auto v = db().clients.filter([&](const Client& c) {
                return c.bankId() == myBankId() && (util::containsCI(c.fullName(), q) || util::containsCI(c.phone(), q));
                });
            std::cout << views::clients(db(), v);
                })
            .add("Добавить клиента", [this] {
            std::string name;
            if (!in::askFullName("ФИО клиента", name)) return;
            const std::string phone = in::askOptionalPhone("Телефон (например, +375 29 123-45-67, Enter — пропустить): ");
            auto c = pc_.directory().addClient(myBankId(), name, phone);
            con::ok("Клиент добавлен (ID: " + std::to_string(c->id()) + ")");
                })
            .add("Изменить данные клиента", [this] {
            auto c = chooseClient(bankClients(), "Выберите клиента");
            if (!c) return;
            std::string name;
            if (!in::askFullName("Новое ФИО", name)) return;
            const std::string phone = in::askOptionalPhone("Новый телефон (Enter — без телефона): ");
            pc_.directory().editClient(c->id(), name, phone);
            con::ok("Данные клиента обновлены");
                })
            .add("Заблокировать / разблокировать клиента", [this] {
            auto c = chooseClient(bankClients(), "Выберите клиента");
            if (!c) return;
            const bool block = c->isActive();
            pc_.directory().setClientStatus(c->id(), block ? UserStatus::Blocked : UserStatus::Active);
            con::ok(block ? "Клиент заблокирован" : "Клиент разблокирован");
                })
            .add("Удалить клиента", [this] {
            auto c = chooseClient(bankClients(), "Выберите клиента");
            if (!c) return;
            if (!in::askYesNo("Удалить клиента «" + c->fullName() + "»?")) return;
            pc_.directory().removeClient(c->id());
            con::ok("Клиент удалён");
                });
        m.run();
    }

    // Меню счетов и кассовых операций для оператора банка.
    void App::opAccounts() {
        Menu m("Счета и кассовые операции");
        m.add("Список счетов банка", [this] { listAccounts(true, myBankId()); })
            .add("Открыть счёт клиенту", [this] {
            auto c = chooseClient(bankClients(), "Выберите клиента");
            if (!c) return;
            int t = 0;
            if (!in::pick("Тип счёта", { toRu(AccountType::Debit), toRu(AccountType::Savings), toRu(AccountType::Premium) }, t)) return;
            auto a = pc_.directory().openAccount(c->id(), static_cast<AccountType>(t));
            con::ok("Открыт счёт " + a->number());
                })
            .add("Внести наличные через кассу", [this] {
            auto a = chooseAccount(bankAccounts(), "Выберите счёт");
            if (!a) return;
            Money amount{};
            if (!in::askMoney("Сумма внесения, BYN", amount)) return;
            auto tx = pc_.cash(*user_, a->number(), amount, true);
            con::ok("Наличные внесены. Новый баланс: " + a->balance().str() + " BYN");
            std::cout << views::receipt(db(), *tx);
                })
            .add("Выдать наличные через кассу", [this] {
            auto a = chooseAccount(bankAccounts(), "Выберите счёт");
            if (!a) return;
            Money amount{};
            if (!in::askMoney("Сумма выдачи, BYN", amount)) return;
            auto tx = pc_.cash(*user_, a->number(), amount, false);
            con::ok("Наличные выданы. Новый баланс: " + a->balance().str() + " BYN");
            std::cout << views::receipt(db(), *tx);
                })
            .add("Заблокировать / разблокировать счёт", [this] {
            auto a = chooseAccount(bankAccounts(), "Выберите счёт");
            if (!a) return;
            if (a->status() == AccountStatus::Closed) { con::warn("Счёт закрыт"); return; }
            const bool block = a->status() == AccountStatus::Open;
            pc_.directory().setAccountStatus(a->number(), block ? AccountStatus::Blocked : AccountStatus::Open);
            con::ok(block ? "Счёт заблокирован" : "Счёт разблокирован");
                })
            .add("Закрыть счёт", [this] {
            auto a = chooseAccount(bankAccounts(), "Выберите счёт");
            if (!a) return;
            if (!in::askYesNo("Закрыть счёт " + a->number() + "?")) return;
            pc_.directory().closeAccount(a->number());
            con::ok("Счёт закрыт");
                })
            .add("Удалить счёт", [this] {
            auto a = chooseAccount(bankAccounts(), "Выберите счёт");
            if (!a) return;
            if (!in::askYesNo("Безвозвратно удалить счёт " + a->number() + "?")) return;
            pc_.directory().removeAccount(a->number());
            con::ok("Счёт удалён");
                });
        m.run();
    }

    // Меню управления привязками телефонов для оператора банка.
    void App::opBindings() {
        Menu m("Привязки телефонов");
        const int b = myBankId();
        m.add("Список привязок банка", [this, b] {
            std::cout << views::bindings(db(), db().bindings.filter([&](const PhoneBinding& x) { return x.bankId() == b; }));
            })
            .add("Привязать номер к счёту", [this] {
            auto a = chooseAccount(bankAccounts(), "Выберите счёт");
            if (!a) return;
            std::string phone;
            if (!in::askPhone("Номер телефона", phone)) return;
            pc_.directory().addBinding(phone, a->number());
            con::ok("Номер привязан");
                })
            .add("Отвязать номер", [this, b] {
            auto list = db().bindings.filter([&](const PhoneBinding& x) { return x.bankId() == b; });
            if (list.empty()) { con::info("Привязок нет"); return; }
            std::vector<std::string> opts;
            for (const auto& x : list) opts.push_back(x->phone() + " -> " + x->accountNumber());
            int idx = 0;
            if (!in::pick("Выберите привязку", opts, idx)) return;
            pc_.directory().removeBinding(list[static_cast<std::size_t>(idx)]->phone());
            con::ok("Привязка удалена");
                });
        m.run();
    }

    // Показывает журнал операций по счетам банка оператора.
    void App::opJournal() {
        const int b = myBankId();
        TxList list;
        std::copy_if(db().journal.begin(), db().journal.end(), std::back_inserter(list),
            [&](const std::shared_ptr<Transaction>& tx) {
                auto fa = db().accounts.find(tx->fromNumber());
                auto ta = db().accounts.find(tx->toNumber());
                return (fa && fa->bankId() == b) || (ta && ta->bankId() == b);
            });
        showJournal(list, "Журнал операций — " + db().bankName(b));
    }

    // Формирует и предлагает сохранить отчёт по банку оператора.
    void App::opReport() {
        std::time_t pFrom = 0, pTo = 0;
        if (!askPeriod(pFrom, pTo)) return;
        const std::string text = ReportService::bankReport(db(), myBankId(), pFrom, pTo);
        std::cout << '\n' << text;
        offerSave("bank_report", text);
    }

    // Меню управления банками-участниками для администратора.
    void App::adminBanks() {
        Menu m("Банки-участники");
        m.add("Список банков", [this] { std::cout << views::banks(db(), db().banks.all()); })
            .add("Добавить банк", [this] {
            std::string code, name;
            if (!in::askBankCode("Код банка (4 буквы, например, MNSK)", code)) return;
            if (!in::askText("Название банка", 2, 40, name)) return;
            auto b = pc_.directory().addBank(code, name);
            con::ok("Банк добавлен (ID: " + std::to_string(b->id()) + ")");
                })
            .add("Переименовать банк", [this] {
            auto banks = db().banks.all();
            std::vector<std::string> opts;
            for (const auto& b : banks) opts.push_back(b->code() + " — " + b->name());
            int idx = 0;
            if (!in::pick("Выберите банк", opts, idx)) return;
            std::string name;
            if (!in::askText("Новое название", 2, 40, name)) return;
            pc_.directory().renameBank(banks[static_cast<std::size_t>(idx)]->id(), name);
            con::ok("Название обновлено");
                })
            .add("Подключить / отключить банк", [this] {
            auto banks = db().banks.all();
            std::vector<std::string> opts;
            for (const auto& b : banks) opts.push_back(b->code() + " — " + b->name() + " [" + toRu(b->status()) + "]");
            int idx = 0;
            if (!in::pick("Выберите банк", opts, idx)) return;
            auto b = banks[static_cast<std::size_t>(idx)];
            const bool disc = b->isConnected();
            pc_.directory().setBankStatus(b->id(), disc ? BankStatus::Disconnected : BankStatus::Connected);
            con::ok(disc ? "Банк отключён" : "Банк подключён");
                })
            .add("Удалить банк", [this] {
            auto banks = db().banks.all();
            std::vector<std::string> opts;
            for (const auto& b : banks) opts.push_back(b->code() + " — " + b->name());
            int idx = 0;
            if (!in::pick("Выберите банк", opts, idx)) return;
            auto b = banks[static_cast<std::size_t>(idx)];
            if (!in::askYesNo("Удалить банк " + b->name() + "?")) return;
            pc_.directory().removeBank(b->id());
            con::ok("Банк удалён");
                });
        m.run();
    }

    // Меню управления учётными записями пользователей для администратора.
    void App::adminUsers() {
        Menu m("Пользователи системы");
        m.add("Список пользователей", [this] { std::cout << views::users(db(), db().users.all()); })
            .add("Создать пользователя", [this] {
            int r = 0;
            if (!in::pick("Роль", { "Клиент", "Оператор банка", "Администратор" }, r)) return;
            const Role role = static_cast<Role>(r);
            int linkedId = 0;
            if (role == Role::Client) {
                auto c = chooseClient(db().clients.all(), "Выберите клиента");
                if (!c) return;
                linkedId = c->id();
            }
            else if (role == Role::Operator) {
                auto banks = db().banks.all();
                std::vector<std::string> opts;
                for (const auto& b : banks) opts.push_back(b->code() + " — " + b->name());
                int idx = 0;
                if (!in::pick("Выберите банк оператора", opts, idx)) return;
                linkedId = banks[static_cast<std::size_t>(idx)]->id();
            }
            std::string login, pw;
            if (!in::askLogin("Логин", login)) return;
            if (!in::askNewPassword("Пароль", pw)) return;
            pc_.directory().addUser(role, login, pw, linkedId, role == Role::Admin);
            con::ok("Пользователь «" + login + "» создан");
                })
            .add("Изменить логин или привязку пользователя", [this] {
            auto list = db().users.all();
            std::vector<std::string> opts;
            for (const auto& u : list) opts.push_back(u->login() + "  (" + u->roleTitle() + ")");
            int idx = 0;
            if (!in::pick("Выберите пользователя", opts, idx)) return;
            auto u = list[static_cast<std::size_t>(idx)];
            std::string newLogin;
            if (!in::askLogin("Новый логин", newLogin)) return;
            int newLinked = u->linkedId();
            if (u->role() == Role::Client) {
                auto c = chooseClient(db().clients.all(), "Выберите клиента");
                if (!c) return;
                newLinked = c->id();
            }
            else if (u->role() == Role::Operator) {
                auto banks = db().banks.all();
                std::vector<std::string> bopts;
                for (const auto& b : banks) bopts.push_back(b->code() + " — " + b->name());
                int bidx = 0;
                if (!in::pick("Выберите банк", bopts, bidx)) return;
                newLinked = banks[static_cast<std::size_t>(bidx)]->id();
            }
            pc_.directory().editUser(u->login(), newLogin, newLinked);
            con::ok("Пользователь обновлён");
                })
            .add("Заблокировать / разблокировать пользователя", [this] {
            auto list = db().users.all();
            std::vector<std::string> opts;
            for (const auto& u : list) opts.push_back(u->login() + " [" + toRu(u->status()) + "]");
            int idx = 0;
            if (!in::pick("Выберите пользователя", opts, idx)) return;
            auto u = list[static_cast<std::size_t>(idx)];
            const bool block = u->isActive();
            pc_.directory().setUserStatus(u->login(), block ? UserStatus::Blocked : UserStatus::Active);
            con::ok(block ? "Пользователь заблокирован" : "Пользователь разблокирован");
                })
            .add("Сбросить пароль пользователя", [this] {
            auto list = db().users.all();
            std::vector<std::string> opts;
            for (const auto& u : list) opts.push_back(u->login() + " (" + u->roleTitle() + ")");
            int idx = 0;
            if (!in::pick("Выберите пользователя", opts, idx)) return;
            std::string pw;
            if (!in::askNewPassword("Новый пароль", pw)) return;
            pc_.directory().resetPassword(list[static_cast<std::size_t>(idx)]->login(), pw);
            con::ok("Пароль сброшен; при следующем входе потребуется смена");
                })
            .add("Удалить пользователя", [this] {
            auto list = db().users.all();
            std::vector<std::string> opts;
            for (const auto& u : list) opts.push_back(u->login() + " (" + u->roleTitle() + ")");
            int idx = 0;
            if (!in::pick("Выберите пользователя", opts, idx)) return;
            auto u = list[static_cast<std::size_t>(idx)];
            if (!in::askYesNo("Удалить пользователя «" + u->login() + "»?")) return;
            pc_.directory().removeUser(u->login(), user_->login());
            con::ok("Пользователь удалён");
                });
        m.run();
    }

    // Просмотр справочников клиентов, счетов и привязок телефонов.
    void App::adminData() {
        Menu m("Просмотр данных");
        m.add("Все клиенты", [this] { listClients(false, 0); })
            .add("Все счета", [this] { listAccounts(false, 0); })
            .add("Все привязки телефонов", [this] { std::cout << views::bindings(db(), db().bindings.all()); });
        m.run();
    }

    // Открывает общий журнал операций всей платёжной системы.
    void App::adminJournal() { showJournal(db().journal, "Журнал операций платёжной системы"); }

    // Формирует и предлагает сохранить сводный отчёт платёжной системы.
    void App::adminSummary() {
        std::time_t pFrom = 0, pTo = 0;
        if (!askPeriod(pFrom, pTo)) return;
        const std::string text = ReportService::systemSummary(db(), pFrom, pTo);
        std::cout << '\n' << text;
        offerSave("system_summary", text);
    }

    // Меню настройки лимитов, комиссий и параметров безопасности.
    void App::adminSettings() {
        Menu m("Настройки системы");
        m.setSubtitle([this] { return "Текущий тариф: " + pc_.feeStrategy().describe(); });
        m.add("Лимиты по типам счетов", [this] {
            int t = 0;
            if (!in::pick("Тип счёта", { toRu(AccountType::Debit), toRu(AccountType::Savings), toRu(AccountType::Premium) }, t)) return;
            const AccountType at = static_cast<AccountType>(t);
            Money single{}, daily{};
            if (!in::askMoney("Разовый лимит, BYN", single)) return;
            if (!in::askMoney("Суточный лимит, BYN", daily)) return;
            db().settings.setLimits(at, single, daily);
            db().saveSettings();
            pc_.events().emit(EventType::DataChange, "Изменены лимиты для счетов «" + toRu(at) + "»");
            con::ok("Лимиты сохранены");
            })
            .add("Комиссия за переводы", [this] {
            int modeIdx = 0;
            if (!in::pick("Режим комиссии", { "Без комиссии", "Фиксированная", "Процентная" }, modeIdx)) return;
            const FeeMode mode = static_cast<FeeMode>(modeIdx);
            Money fixedFee = db().settings.fixedFee();
            double pct = db().settings.feePercent();
            Money minFee = db().settings.feeMin();
            Money maxFee = db().settings.feeMax();
            if (mode == FeeMode::Fixed) {
                if (!in::askMoney("Размер комиссии, BYN", fixedFee, false)) return;
            }
            else if (mode == FeeMode::Percent) {
                if (!in::askDouble("Процент комиссии (0..20)", 0.0, 20.0, pct)) return;
                if (!in::askMoney("Минимальная комиссия, BYN", minFee, false)) return;
                if (!in::askMoney("Максимальная комиссия, BYN", maxFee, false)) return;
            }
            db().settings.setFee(mode, fixedFee, pct, minFee, maxFee);
            db().saveSettings();
            pc_.reloadStrategy();
            pc_.events().emit(EventType::DataChange, "Изменён тариф комиссии: " + pc_.feeStrategy().describe());
            con::ok("Тариф комиссии обновлён");
                })
            .add("Параметры безопасности и антифрода", [this] {
            int mf = db().settings.maxFailedLogins();
            Money fr = db().settings.fraudAmount();
            int ops = db().settings.maxOpsPerMinute();
            Money od = db().settings.premiumOverdraft();
            if (!in::askInt("Макс. неудачных попыток входа (1..10)", 1, 10, mf)) return;
            if (!in::askMoney("Порог контроля крупных сумм, BYN", fr)) return;
            if (!in::askInt("Макс. операций в минуту (1..100)", 1, 100, ops)) return;
            if (!in::askMoney("Овердрафт премиум-счёта, BYN", od, false)) return;
            db().settings.setSecurity(mf, fr, ops, od);
            db().saveSettings();
            pc_.events().emit(EventType::DataChange, "Обновлены параметры безопасности");
            con::ok("Параметры безопасности сохранены");
                })
            .add("Показать все текущие настройки", [this] {
            const auto& s = db().settings;
            util::Table t({ "Параметр", "Значение" });
            t.setAlign(1, util::Table::Align::Right);
            t.addRow({ "Дебетовый: разовый / суточный", s.singleLimit(AccountType::Debit).str() + " / " + s.dailyLimit(AccountType::Debit).str() + " BYN" });
            t.addRow({ "Накопительный: разовый / суточный", s.singleLimit(AccountType::Savings).str() + " / " + s.dailyLimit(AccountType::Savings).str() + " BYN" });
            t.addRow({ "Премиум: разовый / суточный", s.singleLimit(AccountType::Premium).str() + " / " + s.dailyLimit(AccountType::Premium).str() + " BYN" });
            t.addRow({ "Тариф комиссии", pc_.feeStrategy().describe() });
            t.addRow({ "Попыток входа до блокировки", std::to_string(s.maxFailedLogins()) });
            t.addRow({ "Порог антифрода", s.fraudAmount().str() + " BYN" });
            t.addRow({ "Лимит операций в минуту", std::to_string(s.maxOpsPerMinute()) });
            t.addRow({ "Овердрафт премиум-счёта", s.premiumOverdraft().str() + " BYN" });
            std::cout << t;
            in::pause();
                });
        m.run();
    }

    // Меню создания резервных копий и восстановления данных.
    void App::adminBackup() {
        Menu m("Резервное копирование и восстановление");
        m.add("Создать резервную копию", [this] {
            const std::string name = db().backup();
            pc_.events().emit(EventType::System, "Создана резервная копия " + name);
            con::ok("Резервная копия создана: " + name);
            })
            .add("Список резервных копий", [this] {
            const auto list = db().listBackups();
            if (list.empty()) { con::info("Резервных копий пока нет"); return; }
            for (const auto& b : list) std::cout << "  • " << b << '\n';
            in::pause();
                })
            .add("Восстановить из резервной копии", [this] {
            const auto list = db().listBackups();
            if (list.empty()) { con::info("Нет доступных резервных копий"); return; }
            int idx = 0;
            if (!in::pick("Выберите копию для восстановления", list, idx)) return;
            const std::string name = list[static_cast<std::size_t>(idx)];
            if (!in::askYesNo("Текущие данные будут перезаписаны копией " + name + ". Продолжить?")) return;
            db().restore(name);
            pc_.reloadStrategy();
            pc_.events().emit(EventType::System, "Восстановлены данные из копии " + name);
            con::ok("Данные восстановлены из копии " + name);
                });
        m.run();
    }

    // Просмотр последних записей журнала аудита (из буфера памяти или файла audit.log).
    void App::adminAudit() {
        con::section("Журнал аудита");
        auto lines = pc_.audit().recent(40);
        if (lines.empty()) {
            std::ifstream is(pc_.audit().file());
            std::string l;
            while (std::getline(is, l)) lines.push_back(l);
            if (lines.size() > 40) lines.erase(lines.begin(), lines.end() - 40);
        }
        if (lines.empty()) con::info("Записей в журнале аудита пока нет");
        else for (const auto& l : lines) std::cout << "  " << l << '\n';
        in::pause();
    }
} // namespace sbp::ui