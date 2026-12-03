#include "service.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <sstream>

namespace sbp::service {
    using namespace sbp::exc;
    using namespace sbp::model;
    using util::Table;

    // Переводит тип события в читаемое русское название.
    std::string toRu(EventType t) {
        switch (t) {
        case EventType::Login: return "Вход/выход";
        case EventType::LoginFailed: return "Ошибка входа";
        case EventType::UserChange: return "Пользователи";
        case EventType::DataChange: return "Справочники";
        case EventType::TransferDone: return "Перевод выполнен";
        case EventType::TransferRejected: return "Перевод отклонён";
        case EventType::Cash: return "Касса";
        case EventType::System: return "Система";
        }
        return "?";
    }

    // Формирует событие с текущим временем и текущим пользователем и отправляет подписчикам.
    void Subject::emit(EventType t, const std::string& text, const std::string& phone, const std::string& sms) const {
        Event e;
        e.type = t;
        e.text = text;
        e.phone = phone;
        e.smsText = sms;
        e.time = util::now();
        e.actor = actor_.empty() ? "system" : actor_;
        notify(e);
    }

    // Передаёт событие всем зарегистрированным наблюдателям.
    void Subject::notify(const Event& e) const {
        for (const auto& o : observers_) {
            if (o) o->onEvent(e);
        }
    }

    // Записывает событие в кольцевой буфер памяти и дописывает строку в audit.log.
    void AuditObserver::onEvent(const Event& e) {
        const std::string line = "[" + util::formatDateTime(e.time) + "] [" + toRu(e.type) + "] (" + e.actor + ") " + e.text;
        buffer_.push(line);
        std::error_code ec;
        std::filesystem::create_directories(file_.parent_path(), ec);
        std::ofstream os(file_, std::ios::app);
        if (os) os << line << '\n';
    }

    // Выводит SMS-уведомление в консоль, если оно задано и оповещения включены.
    void SmsNotifier::onEvent(const Event& e) {
        if (!enabled_ || e.phone.empty() || e.smsText.empty()) return;
        std::cout << util::console::paint("  [SMS -> " + e.phone + "] " + e.smsText, util::console::Color::Cyan) << '\n';
    }

    // Генерирует случайную шестнадцатеричную соль для хеширования пароля.
    std::string AuthService::generateSalt() {
        std::random_device rd;
        std::seed_seq seq{ rd(), rd(), rd(), rd() };
        std::mt19937_64 gen(seq);
        static const char* digits = "0123456789abcdef";
        std::string s;
        for (int i = 0; i < 16; ++i) s += digits[gen() % 16];
        return s;
    }

    // Вычисляет SHA-256 от связки «соль + пароль».
    std::string AuthService::hashPassword(const std::string& salt, const std::string& password) {
        return util::Sha256::hex(salt + password);
    }

    // Проверяет сложность пароля, генерирует соль и сохраняет хеш в учётной записи.
    void AuthService::setPassword(User& user, const std::string& pw, bool mustChange) {
        std::string why;
        if (!util::isStrongPassword(pw, &why)) throw DataError(why);
        const std::string salt = generateSalt();
        user.setCredentials(salt, hashPassword(salt, pw), mustChange);
    }

    // Выполняет вход в систему с подсчётом неудачных попыток и блокировкой при превышении лимита.
    std::shared_ptr<User> AuthService::login(const std::string& login, const std::string& password) {
        auto user = db_.users.find(login);
        if (!user) {
            events_.emit(EventType::LoginFailed, "Неизвестный логин: " + login);
            throw AccessError("Неверный логин или пароль");
        }
        if (!user->isActive()) {
            events_.emit(EventType::LoginFailed, "Вход в заблокированную учётную запись: " + login);
            throw AccessError("Учётная запись заблокирована. Обратитесь к администратору");
        }
        if (hashPassword(user->salt(), password) != user->passwordHash()) {
            user->registerFailure();
            const int left = db_.settings.maxFailedLogins() - user->failedAttempts();
            if (left <= 0) {
                user->setStatus(UserStatus::Blocked);
                db_.saveUsers();
                events_.emit(EventType::LoginFailed, "Учётная запись " + login + " заблокирована: превышено число попыток");
                throw AccessError("Превышено число попыток входа. Учётная запись заблокирована");
            }
            db_.saveUsers();
            events_.emit(EventType::LoginFailed, "Неверный пароль для " + login);
            throw AccessError("Неверный логин или пароль. Осталось попыток: " + std::to_string(left));
        }
        if (user->failedAttempts() != 0) {
            user->resetFailures();
            db_.saveUsers();
        }
        events_.setActor(login);
        events_.emit(EventType::Login, "Вход в систему, роль: " + user->roleTitle());
        return user;
    }

    // Позволяет пользователю сменить свой пароль после проверки текущего пароля.
    void AuthService::changePassword(User& user, const std::string& oldPw, const std::string& newPw) {
        if (hashPassword(user.salt(), oldPw) != user.passwordHash()) {
            throw AccessError("Текущий пароль указан неверно");
        }
        if (oldPw == newPw) throw DataError("Новый пароль должен отличаться от текущего");
        setPassword(user, newPw, false);
        db_.saveUsers();
        events_.emit(EventType::UserChange, "Пароль изменён пользователем " + user.login());
    }

    // Заполняет базу демонстрационными банками, клиентами, счетами, привязками и балансами.
    std::vector<std::string> DemoData::seed(PaymentCenter& pc) {
        auto& dir = pc.directory();
        pc.events().setActor("demo");
        auto mnsk = dir.addBank("MNSK", "Минск-Банк");
        auto nmnb = dir.addBank("NMNB", "Неман-Банк");
        auto plsb = dir.addBank("PLSB", "Полесье-Банк");
        dir.addUser(Role::Operator, "op_mnsk", "Oper123", mnsk->id());
        dir.addUser(Role::Operator, "op_nmnb", "Oper123", nmnb->id());
        dir.addUser(Role::Operator, "op_plsb", "Oper123", plsb->id());

        struct Spec { std::shared_ptr<Bank> bank; const char* name; const char* phone; const char* login; };
        const Spec specs[] = {
            {mnsk, "Иванов Иван Петрович", "+375291112233", "ivanov"},
            {mnsk, "Петрова Анна Сергеевна", "+375447778899", "petrova"},
            {nmnb, "Сидоров Алексей Николаевич", "+375253334455", "sidorov"},
            {plsb, "Смирнова Ольга Викторовна", "+375336665544", "smirnova"},
        };

        std::vector<std::shared_ptr<Account>> mainAccounts;
        for (const auto& s : specs) {
            auto c = dir.addClient(s.bank->id(), s.name, s.phone);
            dir.addUser(Role::Client, s.login, "Client123", c->id());
            auto acc = dir.openAccount(c->id(), std::string(s.login) == "petrova" ? AccountType::Premium : AccountType::Debit);
            dir.addBinding(s.phone, acc->number());
            mainAccounts.push_back(acc);
        }

        auto ivanovId = pc.db().users.get("ivanov")->linkedId();
        auto savings = dir.openAccount(ivanovId, AccountType::Savings);

        auto opMnsk = pc.db().users.get("op_mnsk");
        auto opNmnb = pc.db().users.get("op_nmnb");
        auto opPlsb = pc.db().users.get("op_plsb");
        pc.cash(*opMnsk, mainAccounts[0]->number(), Money(150000), true);
        pc.cash(*opMnsk, savings->number(), Money(300000), true);
        pc.cash(*opMnsk, mainAccounts[1]->number(), Money(800000), true);
        pc.cash(*opNmnb, mainAccounts[2]->number(), Money(70050), true);
        pc.cash(*opPlsb, mainAccounts[3]->number(), Money(250000), true);

        pc.events().setActor("");
        return {
            "Администратор:     admin    / Admin123  (при первом входе потребуется сменить пароль)",
            "Операторы банков:  op_mnsk, op_nmnb, op_plsb  / Oper123",
            "Клиенты:           ivanov (+375 29 111-22-33), petrova (+375 44 777-88-99),",
            "                   sidorov (+375 25 333-44-55), smirnova (+375 33 666-55-44)  / Client123",
        };
    }

    // Добавляет новый банк с проверкой кода, названия и уникальности.
    std::shared_ptr<Bank> DirectoryService::addBank(const std::string& code, const std::string& rawName) {
        const std::string name = util::trim(rawName);
        if (!util::isValidBankCode(code)) throw DataError("Код банка — 4 латинские заглавные буквы (например, MNSK)");
        if (!util::isValidBankName(name)) throw DataError("Название банка: от 2 до 40 символов");
        if (db_.bankByCode(code)) throw DataError("Банк с кодом " + code + " уже существует");
        if (db_.banks.findIf([&](const Bank& b) { return util::toLowerUtf8(b.name()) == util::toLowerUtf8(name); })) {
            throw DataError("Банк с таким названием уже существует");
        }
        auto bank = std::make_shared<Bank>(Entity::nextId(), code, name);
        db_.banks.add(bank);
        db_.saveBanks();
        log("Добавлен банк " + code + " «" + name + "»");
        return bank;
    }

    // Переименовывает существующий банк.
    void DirectoryService::renameBank(int id, const std::string& rawName) {
        const std::string name = util::trim(rawName);
        if (!util::isValidBankName(name)) throw DataError("Название банка: от 2 до 40 символов");
        auto bank = db_.banks.get(id);
        if (db_.banks.findIf([&](const Bank& b) { return b.id() != id && util::toLowerUtf8(b.name()) == util::toLowerUtf8(name); })) {
            throw DataError("Банк с таким названием уже существует");
        }
        bank->setName(name);
        db_.saveBanks();
        log("Банк " + bank->code() + " переименован: «" + name + "»");
    }

    // Подключает или отключает банк от системы.
    void DirectoryService::setBankStatus(int id, BankStatus status) {
        auto bank = db_.banks.get(id);
        bank->setStatus(status);
        db_.saveBanks();
        log("Банк " + bank->code() + ": " + toRu(status));
    }

    // Удаляет банк, если у него нет клиентов, счетов и операторов.
    void DirectoryService::removeBank(int id) {
        auto bank = db_.banks.get(id);
        if (db_.clients.findIf([&](const Client& c) { return c.bankId() == id; })) {
            throw DataError("Нельзя удалить банк: у него есть клиенты");
        }
        if (db_.accounts.findIf([&](const Account& a) { return a.bankId() == id; })) {
            throw DataError("Нельзя удалить банк: в нём есть счета");
        }
        if (db_.users.findIf([&](const User& u) { return u.role() == Role::Operator && u.linkedId() == id; })) {
            throw DataError("Нельзя удалить банк: сначала удалите его операторов");
        }
        db_.banks.remove(id);
        db_.saveBanks();
        log("Удалён банк " + bank->code());
    }

    // Добавляет клиента в указанный банк.
    std::shared_ptr<Client> DirectoryService::addClient(int bankId, const std::string& rawName, const std::string& phone) {
        const std::string name = util::trim(rawName);
        auto bank = db_.banks.get(bankId);
        if (!util::isValidFullName(name)) throw DataError("ФИО: минимум два слова, только буквы, пробел, дефис (5–60 символов)");
        std::string norm;
        if (!phone.empty()) {
            norm = util::normalizePhone(phone);
            if (norm.empty()) throw DataError("Некорректный номер телефона. Пример: +375 29 123-45-67");
        }
        auto client = std::make_shared<Client>(Entity::nextId(), name, bankId, norm);
        db_.clients.add(client);
        db_.saveClients();
        log("Добавлен клиент «" + name + "» в банк " + bank->code());
        return client;
    }

    // Редактирует ФИО и телефон клиента.
    void DirectoryService::editClient(int id, const std::string& rawName, const std::string& phone) {
        auto client = db_.clients.get(id);
        const std::string name = util::trim(rawName);
        if (!util::isValidFullName(name)) throw DataError("ФИО: минимум два слова, только буквы, пробел, дефис (5–60 символов)");
        std::string norm;
        if (!phone.empty()) {
            norm = util::normalizePhone(phone);
            if (norm.empty()) throw DataError("Некорректный номер телефона. Пример: +375 29 123-45-67");
        }
        client->setFullName(name);
        client->setPhone(norm);
        db_.saveClients();
        log("Изменены данные клиента №" + std::to_string(id));
    }

    // Изменяет статус клиента (активен / заблокирован).
    void DirectoryService::setClientStatus(int id, UserStatus status) {
        auto client = db_.clients.get(id);
        client->setStatus(status);
        db_.saveClients();
        log("Клиент «" + client->fullName() + "»: " + toRu(status));
    }

    // Удаляет клиента без счетов вместе с его учётной записью.
    void DirectoryService::removeClient(int id) {
        auto client = db_.clients.get(id);
        if (!db_.accountsOfClient(id).empty()) {
            throw DataError("Нельзя удалить клиента: у него есть счета (сначала закройте и удалите их)");
        }
        for (const auto& u : db_.users.filter([&](const User& u) { return u.role() == Role::Client && u.linkedId() == id; })) {
            db_.users.remove(u->login());
        }
        db_.clients.remove(id);
        db_.saveClients();
        db_.saveUsers();
        log("Удалён клиент «" + client->fullName() + "»");
    }

    // Открывает новый счёт заданного типа активному клиенту подключённого банка.
    std::shared_ptr<Account> DirectoryService::openAccount(int clientId, AccountType type) {
        auto client = db_.clients.get(clientId);
        if (!client->isActive()) throw AccessError("Клиент заблокирован — открыть счёт нельзя");
        auto bank = db_.banks.get(client->bankId());
        if (!bank->isConnected()) throw AccessError("Банк отключён от системы");
        int id = Entity::nextId();
        std::string number = util::makeIban(bank->code(), id);
        while (db_.accounts.contains(number)) {
            id = Entity::nextId();
            number = util::makeIban(bank->code(), id);
        }
        auto acc = AccountFactory::create(type, id, number, clientId, bank->id(), db_.settings.premiumOverdraft());
        db_.accounts.add(acc);
        db_.saveAccounts();
        log("Открыт счёт " + number + " (" + acc->typeTitle() + ") клиенту «" + client->fullName() + "»");
        return acc;
    }

    // Блокирует или разблокирует открытый счёт.
    void DirectoryService::setAccountStatus(const std::string& number, AccountStatus status) {
        auto acc = db_.accounts.get(number);
        if (acc->status() == AccountStatus::Closed) throw AccessError("Закрытый счёт изменить нельзя");
        if (status == AccountStatus::Closed) throw DataError("Для закрытия используйте операцию «Закрыть счёт»");
        acc->setStatus(status);
        db_.saveAccounts();
        log("Счёт " + number + ": " + toRu(status));
    }

    // Закрывает счёт с нулевым балансом и снимает связанные привязки телефонов.
    void DirectoryService::closeAccount(const std::string& number) {
        auto acc = db_.accounts.get(number);
        if (acc->status() == AccountStatus::Closed) throw AccessError("Счёт уже закрыт");
        if (acc->balance() != Money(0) || acc->reserved() != Money(0)) {
            throw DataError("Нельзя закрыть счёт с ненулевым остатком (" + acc->balance().str() + " BYN). Снимите средства");
        }
        for (const auto& b : db_.bindingsOfAccount(number)) db_.bindings.remove(b->phone());
        acc->setStatus(AccountStatus::Closed);
        db_.saveAccounts();
        db_.saveBindings();
        log("Закрыт счёт " + number);
    }

    // Безвозвратно удаляет счёт без остатка, привязок и истории операций.
    void DirectoryService::removeAccount(const std::string& number) {
        auto acc = db_.accounts.get(number);
        if (acc->balance() != Money(0)) throw DataError("Нельзя удалить счёт с ненулевым остатком");
        if (!db_.bindingsOfAccount(number).empty()) throw DataError("Нельзя удалить счёт: к нему привязаны номера телефонов");
        if (!db_.transactionsOf(number).empty()) {
            throw DataError("Нельзя удалить счёт: по нему есть операции. Используйте закрытие счёта");
        }
        db_.accounts.remove(number);
        db_.saveAccounts();
        log("Удалён счёт " + number);
    }

    // Привязывает номер телефона к открытому счёту.
    std::shared_ptr<PhoneBinding> DirectoryService::addBinding(const std::string& phone, const std::string& number) {
        const std::string norm = util::normalizePhone(phone);
        if (norm.empty()) throw DataError("Некорректный номер телефона. Пример: +375 29 123-45-67");
        auto acc = db_.accounts.get(number);
        if (!acc->isOpen()) throw AccessError("К неоткрытому счёту нельзя привязать номер");
        auto client = db_.clients.get(acc->clientId());
        if (!client->isActive()) throw AccessError("Клиент заблокирован");
        if (db_.bindings.contains(norm)) throw DataError("Номер " + norm + " уже привязан к другому счёту");
        auto b = std::make_shared<PhoneBinding>(Entity::nextId(), norm, acc->bankId(), number);
        db_.bindings.add(b);
        db_.saveBindings();
        log("Номер " + norm + " привязан к счёту " + number);
        return b;
    }

    // Удаляет привязку номера телефона.
    void DirectoryService::removeBinding(const std::string& phone) {
        db_.bindings.get(phone);
        db_.bindings.remove(phone);
        db_.saveBindings();
        log("Удалена привязка номера " + phone);
    }

    // Создаёт нового пользователя системы с проверкой логина, связей и пароля.
    std::shared_ptr<User> DirectoryService::addUser(Role role, const std::string& login, const std::string& password,
        int linkedId, bool mustChange) {
        if (!util::isValidLogin(login)) throw DataError("Логин: 3–20 символов, латиница, цифры, «_», начинается с буквы");
        if (db_.users.contains(login)) throw DataError("Пользователь «" + login + "» уже существует");
        if (role == Role::Client) {
            db_.clients.get(linkedId);
            if (db_.users.findIf([&](const User& u) { return u.role() == Role::Client && u.linkedId() == linkedId; })) {
                throw DataError("У этого клиента уже есть учётная запись");
            }
        }
        else if (role == Role::Operator) {
            db_.banks.get(linkedId);
        }
        else {
            linkedId = 0;
        }
        auto user = UserFactory::create(role, Entity::nextId(), login, linkedId);
        auth_.setPassword(*user, password, mustChange);
        db_.users.add(user);
        db_.saveUsers();
        events_.emit(EventType::UserChange, "Создан пользователь " + login + " (" + toRu(role) + ")");
        return user;
    }

    // Изменяет логин и/или привязку пользователя.
    void DirectoryService::editUser(const std::string& login, const std::string& newLogin, int newLinkedId) {
        auto user = db_.users.get(login);
        if (newLogin != login) {
            if (!util::isValidLogin(newLogin)) throw DataError("Некорректный логин");
            if (db_.users.contains(newLogin)) throw DataError("Логин «" + newLogin + "» уже занят");
        }
        if (user->role() == Role::Client && newLinkedId != user->linkedId()) {
            db_.clients.get(newLinkedId);
            if (db_.users.findIf([&](const User& u) { return u.role() == Role::Client && u.linkedId() == newLinkedId; })) {
                throw DataError("У этого клиента уже есть учётная запись");
            }
        }
        if (user->role() == Role::Operator && newLinkedId != user->linkedId()) db_.banks.get(newLinkedId);
        if (newLogin != login) {
            db_.users.remove(login);
            user->setLogin(newLogin);
            db_.users.add(user);
        }
        if (user->role() != Role::Admin) user->setLinkedId(newLinkedId);
        db_.saveUsers();
        events_.emit(EventType::UserChange, "Изменён пользователь " + login + (newLogin != login ? " -> " + newLogin : ""));
    }

    // Блокирует или разблокирует пользователя.
    void DirectoryService::setUserStatus(const std::string& login, UserStatus status) {
        auto user = db_.users.get(login);
        user->setStatus(status);
        if (status == UserStatus::Active) user->resetFailures();
        db_.saveUsers();
        events_.emit(EventType::UserChange, "Пользователь " + login + ": " + toRu(status));
    }

    // Сбрасывает пароль пользователя с требованием сменить его при следующем входе.
    void DirectoryService::resetPassword(const std::string& login, const std::string& newPassword) {
        auto user = db_.users.get(login);
        auth_.setPassword(*user, newPassword, true);
        user->resetFailures();
        db_.saveUsers();
        events_.emit(EventType::UserChange, "Сброшен пароль пользователя " + login);
    }

    // Удаляет пользователя с защитой от самоудаления и удаления последнего администратора.
    void DirectoryService::removeUser(const std::string& login, const std::string& actorLogin) {
        auto user = db_.users.get(login);
        if (login == actorLogin) throw AccessError("Нельзя удалить собственную учётную запись");
        if (user->role() == Role::Admin &&
            db_.users.count([](const User& u) { return u.role() == Role::Admin; }) <= 1) {
            throw DataError("Нельзя удалить последнего администратора");
        }
        db_.users.remove(login);
        db_.saveUsers();
        events_.emit(EventType::UserChange, "Удалён пользователь " + login);
    }

    // Рассчитывает фиксированную комиссию для межбанковских переводов.
    Money FixedFee::calculate(Money, const Account& from, bool interbank) const {
        return interbank ? fee_.scaled(from.feeFactor()) : Money(0);
    }

    // Возвращает описание фиксированного тарифа.
    std::string FixedFee::describe() const {
        return "Фиксированная: " + fee_.str() + " BYN за межбанковский перевод";
    }

    // Рассчитывает процентную комиссию с учётом минимума, максимума и скидки счёта.
    Money PercentFee::calculate(Money amount, const Account& from, bool interbank) const {
        if (!interbank) return Money(0);
        Money fee = amount.percent(percent_);
        if (fee < min_) fee = min_;
        if (fee > max_) fee = max_;
        return fee.scaled(from.feeFactor());
    }

    // Возвращает описание процентного тарифа.
    std::string PercentFee::describe() const {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.2f", percent_);
        std::string p = buf;
        for (char& c : p) if (c == '.') c = ',';
        return "Процентная: " + p + "% (мин. " + min_.str() + ", макс. " + max_.str() + " BYN)";
    }

    // Создаёт стратегию комиссии согласно настройкам системы.
    std::unique_ptr<FeeStrategy> FeeStrategyFactory::create(const Settings& s) {
        switch (s.feeMode()) {
        case FeeMode::None: return std::unique_ptr<FeeStrategy>(new NoFee());
        case FeeMode::Fixed: return std::unique_ptr<FeeStrategy>(new FixedFee(s.fixedFee()));
        case FeeMode::Percent: return std::unique_ptr<FeeStrategy>(new PercentFee(s.feePercent(), s.feeMin(), s.feeMax()));
        }
        return std::unique_ptr<FeeStrategy>(new NoFee());
    }

    // Переводит ключ сортировки в русское название.
    std::string toRu(SortKey k) {
        switch (k) {
        case SortKey::Date: return "дата";
        case SortKey::Amount: return "сумма";
        case SortKey::Status: return "статус";
        case SortKey::Kind: return "тип";
        case SortKey::Id: return "номер";
        }
        return "?";
    }

    // Формирует текстовое описание активных фильтров журнала.
    std::string TxFilter::describe() const {
        std::vector<std::string> parts;
        if (hasStatus) parts.push_back("статус: " + toRu(status));
        if (hasKind) parts.push_back("тип: " + toRu(kind));
        if (hasFrom || hasTo) {
            parts.push_back("период: " + (hasFrom ? util::formatDate(from) : std::string("…")) +
                " — " + (hasTo ? util::formatDate(to) : std::string("…")));
        }
        if (hasMinAmount || hasMaxAmount) {
            parts.push_back("сумма: " + (hasMinAmount ? minAmount.str() : std::string("…")) +
                " — " + (hasMaxAmount ? maxAmount.str() : std::string("…")));
        }
        if (hasBankId) parts.push_back("по банку");
        std::string r;
        for (std::size_t i = 0; i < parts.size(); ++i) r += (i ? "; " : "") + parts[i];
        return r.empty() ? "нет" : r;
    }

    // Отбирает операции по заданным критериям фильтрации.
    JournalQuery::TxList JournalQuery::filter(const TxList& src, const TxFilter& f, const storage::Database& db) {
        TxList out;
        auto ofBank = [&](const std::string& number) {
            auto a = db.accounts.find(number);
            return a && a->bankId() == f.bankId;
            };
        std::copy_if(src.begin(), src.end(), std::back_inserter(out), [&](const std::shared_ptr<Transaction>& tx) {
            if (f.hasStatus && tx->status() != f.status) return false;
            if (f.hasKind && tx->kind() != f.kind) return false;
            if (f.hasFrom && tx->time() < f.from) return false;
            if (f.hasTo && tx->time() > f.to) return false;
            if (f.hasMinAmount && tx->amount() < f.minAmount) return false;
            if (f.hasMaxAmount && tx->amount() > f.maxAmount) return false;
            if (f.hasBankId && !(ofBank(tx->fromNumber()) || ofBank(tx->toNumber()))) return false;
            return true;
            });
        return out;
    }

    // Собирает все текстовые поля операции для полнотекстового поиска.
    std::string JournalQuery::searchableText(const Transaction& tx, const storage::Database& db) {
        std::string s = std::to_string(tx.id()) + " " + tx.fromNumber() + " " + tx.toNumber() + " " +
            db.ownerName(tx.fromNumber()) + " " + db.ownerName(tx.toNumber()) + " " +
            tx.comment() + " " + tx.reason() + " " + tx.kindTitle();
        if (auto pt = dynamic_cast<const PhoneTransfer*>(&tx)) s += " " + pt->phone();
        return s;
    }

    // Ищет операции по текстовому запросу без учёта регистра.
    JournalQuery::TxList JournalQuery::search(const TxList& src, const std::string& text, const storage::Database& db) {
        const std::string needle = util::trim(text);
        if (needle.empty()) return src;
        TxList out;
        std::copy_if(src.begin(), src.end(), std::back_inserter(out),
            [&](const std::shared_ptr<Transaction>& tx) { return util::containsCI(searchableText(*tx, db), needle); });
        return out;
    }

    // Сортирует список операций по выбранному полю и направлению.
    void JournalQuery::sortBy(TxList& list, SortKey key, bool asc) {
        std::stable_sort(list.begin(), list.end(), [&](const std::shared_ptr<Transaction>& a, const std::shared_ptr<Transaction>& b) {
            bool less = false, greater = false;
            switch (key) {
            case SortKey::Date: less = a->time() < b->time(); greater = a->time() > b->time(); break;
            case SortKey::Amount: less = a->amount() < b->amount(); greater = a->amount() > b->amount(); break;
            case SortKey::Status: less = a->status() < b->status(); greater = a->status() > b->status(); break;
            case SortKey::Kind: less = a->kind() < b->kind(); greater = a->kind() > b->kind(); break;
            case SortKey::Id: less = a->id() < b->id(); greater = a->id() > b->id(); break;
            }
            if (less == greater) return a->id() < b->id();
            return asc ? less : greater;
            });
    }

    // Проверяет, что оба счёта находятся в статусе «Открыт».
    void AccountStatusRule::check(const TransferContext& c) const {
        if (c.from.status() != AccountStatus::Open) {
            throw AccessError("Счёт отправителя недоступен для операций (" + toRu(c.from.status()) + ")");
        }
        if (c.to.status() != AccountStatus::Open) {
            throw AccessError("Счёт получателя недоступен для зачисления");
        }
    }

    // Запрещает перевод со счёта на тот же самый счёт.
    void DifferentAccountsRule::check(const TransferContext& c) const {
        if (c.from.number() == c.to.number()) {
            throw DataError("Нельзя переводить деньги на тот же счёт");
        }
    }

    // Проверяет положительность и верхнюю границу суммы перевода.
    void AmountRule::check(const TransferContext& c) const {
        if (c.amount <= Money(0)) throw DataError("Сумма перевода должна быть положительной");
        if (c.amount > Money(100000000)) throw DataError("Сумма перевода слишком велика");
    }

    // Проверяет разовый лимит для типа счёта отправителя.
    void SingleLimitRule::check(const TransferContext& c) const {
        const Money limit = c.settings.singleLimit(c.from.type());
        if (c.amount > limit) {
            throw DataError("Превышен разовый лимит перевода (" + limit.str() + " BYN)");
        }
    }

    // Проверяет суточный лимит переводов с учётом уже отправленных сегодня средств.
    void DailyLimitRule::check(const TransferContext& c) const {
        const Money limit = c.settings.dailyLimit(c.from.type());
        if (c.spentToday + c.amount > limit) {
            throw DataError("Превышен суточный лимит переводов (" + limit.str() + " BYN)");
        }
    }

    // Проверяет антифрод-правила по сумме операции и частоте переводов за минуту.
    void AntiFraudRule::check(const TransferContext& c) const {
        if (c.amount > c.settings.fraudAmount()) {
            throw DataError("Сумма превышает порог антифрод-контроля. Обратитесь в банк");
        }
        if (c.recentOps >= c.settings.maxOpsPerMinute()) {
            throw DataError("Слишком частые операции. Повторите попытку через минуту");
        }
    }

    // Проверяет наличие достаточных средств с учётом комиссии.
    void FundsRule::check(const TransferContext& c) const {
        if (!c.from.canDebit(c.amount, c.fee)) {
            throw DataError("Недостаточно средств на счёте");
        }
    }

    // Собирает последовательную цепочку правил проверки перевода.
    std::unique_ptr<Rule> RuleChainBuilder::build() {
        auto head = std::unique_ptr<Rule>(new AccountStatusRule());
        Rule* tail = head.get();
        tail = tail->setNext(std::unique_ptr<Rule>(new DifferentAccountsRule()));
        tail = tail->setNext(std::unique_ptr<Rule>(new AmountRule()));
        tail = tail->setNext(std::unique_ptr<Rule>(new SingleLimitRule()));
        tail = tail->setNext(std::unique_ptr<Rule>(new DailyLimitRule()));
        tail = tail->setNext(std::unique_ptr<Rule>(new AntiFraudRule()));
        tail->setNext(std::unique_ptr<Rule>(new FundsRule()));
        return head;
    }

    // Возвращает единственный экземпляр PaymentCenter (паттерн «Одиночка»).
    PaymentCenter& PaymentCenter::instance() {
        static PaymentCenter pc;
        return pc;
    }

    // Создаёт рабочие каталоги, загружает базу, создаёт администратора при первом запуске.
    bool PaymentCenter::initialize(const std::filesystem::path& baseDir) {
        namespace fs = std::filesystem;
        const fs::path data = baseDir / "data";
        reportsDir_ = baseDir / "reports";
        std::error_code ec;
        fs::create_directories(data, ec);
        if (ec) throw StorageError("Не удалось создать каталог данных: " + data.string());
        fs::create_directories(reportsDir_, ec);
        fs::create_directories(baseDir / "backup", ec);

        db_.reset(new storage::Database(data, baseDir / "backup"));
        events_ = Subject();
        audit_.reset(new AuditObserver(data / "audit.log"));
        events_.attach(audit_);
        events_.attach(std::make_shared<SmsNotifier>());
        auth_.reset(new AuthService(*db_, events_));
        dir_.reset(new DirectoryService(*db_, events_, *auth_));

        db_->load();
        reloadStrategy();
        chain_ = RuleChainBuilder::build();

        const bool first = db_->isEmpty();
        if (!db_->users.findIf([](const User& u) { return u.role() == Role::Admin; })) {
            events_.setActor("system");
            dir_->addUser(Role::Admin, "admin", "Admin123", 0, true);
            db_->saveSettings();
        }
        return first;
    }

    // Пересобирает стратегию расчёта комиссии после изменения настроек.
    void PaymentCenter::reloadStrategy() { fee_ = FeeStrategyFactory::create(db_->settings); }

    // Проверяет, что банк подключён к системе платежей.
    void PaymentCenter::requireBankConnected(int bankId) const {
        auto b = db_->banks.find(bankId);
        if (!b || !b->isConnected()) {
            throw AccessError("Банк «" + (b ? b->name() : std::string("?")) + "» временно отключён от системы");
        }
    }

    // Проверяет длину комментария к переводу.
    void PaymentCenter::validateComment(const std::string& comment) {
        if (util::utf8Length(comment) > 100) throw DataError("Комментарий не должен превышать 100 символов");
    }

    // Находит получателя перевода по номеру телефона.
    RecipientInfo PaymentCenter::resolvePhone(const std::string& phone) const {
        const std::string norm = util::normalizePhone(phone);
        if (norm.empty()) throw DataError("Некорректный номер телефона. Пример: +375 29 123-45-67");
        auto binding = db_->bindings.find(norm);
        if (!binding) throw DataError("Получатель с номером " + norm + " не найден в системе быстрых платежей");
        RecipientInfo r = resolveAccount(binding->accountNumber());
        r.phone = norm;
        return r;
    }

    // Находит получателя перевода и его банк по номеру счёта.
    RecipientInfo PaymentCenter::resolveAccount(const std::string& rawNumber) const {
        std::string number;
        for (char c : rawNumber) if (c != ' ') number += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (!util::isValidIban(number)) {
            throw DataError("Некорректный номер счёта (проверьте символы и контрольные цифры)");
        }
        auto acc = db_->accounts.find(number);
        if (!acc) throw DataError("Счёт получателя не найден");
        RecipientInfo r;
        r.accountNumber = number;
        r.bankId = acc->bankId();
        r.bankName = db_->bankName(acc->bankId());
        r.maskedOwner = util::maskedName(db_->ownerName(number));
        return r;
    }

    // Возвращает расчётную комиссию за перевод между счетами.
    Money PaymentCenter::quoteFee(const Account& from, const Account& to, Money amount) const {
        return fee_->calculate(amount, from, from.bankId() != to.bankId());
    }

    // Инициирует перевод по номеру телефона.
    std::shared_ptr<Transaction> PaymentCenter::transferByPhone(const User& actor, const std::string& fromNumber,
        const std::string& phone, Money amount, const std::string& comment) {
        const std::string norm = util::normalizePhone(phone);
        if (norm.empty()) throw DataError("Некорректный номер телефона");
        if (amount <= Money(0)) throw DataError("Сумма перевода должна быть положительной");
        validateComment(comment);
        auto tx = std::make_shared<PhoneTransfer>(Entity::nextId(), fromNumber, norm, amount, comment);
        return execute(actor, tx, [&]() { return db_->accounts.get(resolvePhone(norm).accountNumber); });
    }

    // Инициирует перевод по номеру счёта.
    std::shared_ptr<Transaction> PaymentCenter::transferByAccount(const User& actor, const std::string& fromNumber,
        const std::string& toNumber, Money amount, const std::string& comment) {
        if (amount <= Money(0)) throw DataError("Сумма перевода должна быть положительной");
        validateComment(comment);
        auto tx = std::make_shared<AccountTransfer>(Entity::nextId(), fromNumber, "", amount, comment);
        return execute(actor, tx, [&]() { return db_->accounts.get(resolveAccount(toNumber).accountNumber); });
    }

    // Выполняет перевод: проверка прав и правил, резервирование, зачисление, списание и откат при сбое.
    std::shared_ptr<Transaction> PaymentCenter::execute(const User& actor, const std::shared_ptr<Transfer>& tx,
        const std::function<std::shared_ptr<Account>()>& resolveTo) {
        auto from = db_->accounts.find(tx->fromNumber());
        if (!from) throw DataError("Счёт отправителя не найден");
        if (actor.role() != Role::Client || actor.linkedId() != from->clientId()) {
            throw AccessError("Нельзя выполнять переводы с чужого счёта");
        }
        try {
            auto client = db_->clients.find(from->clientId());
            if (!client || !client->isActive()) throw AccessError("Клиент заблокирован, операции невозможны");
            auto to = resolveTo();
            tx->setTo(to->number());
            const bool inter = from->bankId() != to->bankId();
            tx->setInterbank(inter);
            requireBankConnected(from->bankId());
            requireBankConnected(to->bankId());
            tx->setFee(fee_->calculate(tx->amount(), *from, inter));

            const std::time_t now = util::now();
            const std::time_t dayStart = util::startOfDay(now);
            Money spent(0);
            int recent = 0;
            for (const auto& t : db_->transactionsOf(from->number())) {
                if (!t->isTransfer() || t->fromNumber() != from->number()) continue;
                if (t->status() == TxStatus::Done && t->time() >= dayStart) spent += t->amount();
                if (t->time() >= now - 60) ++recent;
            }

            TransferContext ctx{ *from, *to, tx->amount(), tx->fee(), db_->settings, spent, recent };
            chain_->handle(ctx);

            from->reserve(tx->totalDebit());
            tx->setStatus(TxStatus::Reserved);
            try { to->credit(tx->amount()); }
            catch (...) { from->releaseReserve(tx->totalDebit()); throw; }
            from->commitDebit(tx->totalDebit());
            tx->setStatus(TxStatus::Done);
        }
        catch (const BankingException& e) {
            tx->setStatus(TxStatus::Rejected, e.what());
            finalize(tx);
            throw;
        }
        finalize(tx);
        return tx;
    }

    // Записывает перевод в журнал, сохраняет счета и рассылает события/SMS.
    void PaymentCenter::finalize(const std::shared_ptr<Transfer>& tx) {
        db_->addToJournal(tx);
        db_->saveAccounts();
        const std::string summary = "№" + std::to_string(tx->id()) + ": " + tx->fromNumber() + " -> " +
            (tx->toNumber().empty() ? std::string("?") : tx->toNumber()) + ", " + tx->amount().str() + " BYN";
        if (tx->status() != TxStatus::Done) {
            events_.emit(EventType::TransferRejected, "Перевод " + summary + " отклонён: " + tx->reason());
            return;
        }
        std::string phone;
        if (auto pt = std::dynamic_pointer_cast<PhoneTransfer>(tx)) phone = pt->phone();
        else if (auto owner = db_->ownerOf(tx->toNumber())) phone = owner->phone();
        const std::string sender = util::maskedName(db_->ownerName(tx->fromNumber()));
        std::string sms;
        if (!phone.empty()) {
            auto to = db_->accounts.find(tx->toNumber());
            sms = "Поступление " + tx->amount().str() + " BYN от " + sender + ", баланс: " +
                (to ? to->balance().str() : std::string("?")) + " BYN";
        }
        events_.emit(EventType::TransferDone, "Перевод " + summary + " выполнен, комиссия " + tx->fee().str() + " BYN",
            phone, sms);
    }

    // Выполняет кассовое внесение или снятие наличных оператором банка.
    std::shared_ptr<Transaction> PaymentCenter::cash(const User& actor, const std::string& number, Money amount, bool deposit) {
        auto acc = db_->accounts.get(number);
        if (actor.role() != Role::Operator || actor.linkedId() != acc->bankId()) {
            throw AccessError("Кассовые операции доступны только оператору банка-владельца счёта");
        }
        if (amount <= Money(0)) throw DataError("Сумма должна быть положительной");
        if (amount > Money(100000000)) throw DataError("Сумма кассовой операции не должна превышать 1 000 000 BYN");
        if (!acc->isOpen()) throw AccessError("Счёт недоступен для операций (" + toRu(acc->status()) + ")");
        if (deposit) acc->credit(amount);
        else acc->debit(amount);
        auto tx = std::make_shared<CashOperation>(Entity::nextId(), number, amount, deposit);
        tx->setStatus(TxStatus::Done);
        db_->addToJournal(tx);
        db_->saveAccounts();
        events_.emit(EventType::Cash, std::string(deposit ? "Внесение " : "Снятие ") + amount.str() + " BYN, счёт " + number);
        return tx;
    }

    namespace {
        // Формирует шапку отчёта с заголовком и временем формирования.
        std::string banner(const std::string& title) {
            std::ostringstream o;
            o << util::repeat("═", 78) << "\n" << util::center(title, 78) << "\n" << util::repeat("═", 78) << "\n";
            o << "Сформирован: " << util::formatDateTime(util::now()) << "\n";
            return o.str();
        }

        // Формирует читаемое описание периода отчёта.
        std::string period(std::time_t from, std::time_t to) {
            return (from <= 0 ? std::string("с начала работы") : util::formatDate(from)) + " — " + util::formatDate(to);
        }

        struct Summary {
            int count = 0;
            Money sum{};
            Money fees{};
        };
    } // namespace

    // Формирует краткую подпись счёта с владельцем и последними цифрами номера.
    std::string ReportService::accountLabel(const storage::Database& db, const std::string& number) {
        if (number.empty()) return "—";
        const std::string tail = number.size() > 4 ? number.substr(number.size() - 4) : number;
        return util::shortName(db.ownerName(number)) + " …" + tail;
    }

    // Строит таблицу операций журнала.
    Table ReportService::journalTable(const storage::Database& db, const TxList& list) {
        Table t({ "№", "Дата", "Тип", "Отправитель", "Получатель", "Сумма", "Комиссия", "Статус" });
        t.setAlign(5, Table::Align::Right);
        t.setAlign(6, Table::Align::Right);
        t.setAlign(0, Table::Align::Right);
        for (const auto& tx : list) {
            std::string kind;
            switch (tx->kind()) {
            case TxKind::PhoneTransfer: kind = "По тел."; break;
            case TxKind::AccountTransfer: kind = "По счёту"; break;
            case TxKind::CashDeposit: kind = "Внесение"; break;
            case TxKind::CashWithdrawal: kind = "Снятие"; break;
            }
            t.addRow({
                std::to_string(tx->id()), util::formatShortDateTime(tx->time()), kind,
                tx->kind() == TxKind::CashDeposit ? "Касса" : accountLabel(db, tx->fromNumber()),
                tx->kind() == TxKind::CashWithdrawal ? "Касса" : accountLabel(db, tx->toNumber()),
                tx->amount().str(), tx->fee().str(), toRu(tx->status())
                });
        }
        return t;
    }

    // Формирует выписку по счёту с входящим/исходящим остатком и оборотами за период.
    std::string ReportService::accountStatement(const storage::Database& db, const std::string& number,
        std::time_t from, std::time_t to) {
        auto acc = db.accounts.get(number);
        const auto all = db.transactionsOf(number);
        Money afterStart(0);
        for (const auto& tx : all) if (tx->time() >= from) afterStart += tx->deltaFor(number);
        const Money opening = acc->balance() - afterStart;

        Table t({ "Дата", "№", "Операция", "Контрагент", "Приход", "Расход", "Комиссия", "Остаток" });
        for (int c : {0, 1, 4, 5, 6, 7}) t.setAlign(static_cast<std::size_t>(c), Table::Align::Right);

        Money running = opening, totalIn(0), totalOut(0), totalFee(0);
        int rejected = 0;
        for (const auto& tx : all) {
            if (tx->time() < from || tx->time() > to) continue;
            if (tx->status() == TxStatus::Rejected && tx->fromNumber() == number) { ++rejected; continue; }
            if (tx->status() != TxStatus::Done) continue;
            const Money d = tx->deltaFor(number);
            running += d;
            const bool incoming = tx->toNumber() == number;
            std::string who;
            if (tx->kind() == TxKind::CashDeposit || tx->kind() == TxKind::CashWithdrawal) who = "Касса банка";
            else if (incoming) who = util::shortName(db.ownerName(tx->fromNumber()));
            else who = util::shortName(db.ownerName(tx->toNumber()));
            if (!incoming) {
                if (auto pt = dynamic_cast<const PhoneTransfer*>(tx.get())) who += " " + pt->phone();
            }
            if (incoming) totalIn += tx->amount();
            else { totalOut += tx->amount(); totalFee += tx->fee(); }
            t.addRow({
                util::formatShortDateTime(tx->time()), std::to_string(tx->id()), tx->kindTitle(), who,
                incoming ? tx->amount().str() : "", incoming ? "" : tx->amount().str(),
                (!incoming && tx->fee() != Money(0)) ? tx->fee().str() : "", running.str()
                });
        }

        std::ostringstream o;
        o << banner("ВЫПИСКА ПО СЧЁТУ");
        o << "Счёт:      " << number << "\n"
            << "Тип:       " << acc->typeTitle() << " (" << toRu(acc->status()) << ")\n"
            << "Владелец:  " << db.ownerName(number) << "\n"
            << "Банк:      " << db.bankName(acc->bankId()) << "\n"
            << "Период:    " << period(from, to) << "\n\n"
            << "Остаток на начало периода: " << opening.str() << " BYN\n\n"
            << t.render(30) << "\n"
            << "Итого приход:        " << totalIn.str() << " BYN\n"
            << "Итого расход:        " << totalOut.str() << " BYN\n"
            << "Комиссии:            " << totalFee.str() << " BYN\n"
            << "Остаток на конец:    " << running.str() << " BYN\n"
            << "Отклонённых операций за период: " << rejected << "\n"
            << "Текущий баланс счёта: " << acc->balance().str() << " BYN, доступно: "
            << acc->availableBalance().str() << " BYN\n";
        return o.str();
    }

    // Формирует отчёт об операциях конкретного банка за период.
    std::string ReportService::bankReport(const storage::Database& db, int bankId, std::time_t from, std::time_t to) {
        auto bank = db.banks.get(bankId);
        auto ofBank = [&](const std::string& n) {
            auto a = db.accounts.find(n);
            return a && a->bankId() == bankId;
            };
        TxList rows;
        int rejected = 0;
        Summary out, in, deposits, withdrawals, interOut, interIn;
        std::map<std::time_t, Summary> perDay;
        for (const auto& tx : db.journal) {
            if (tx->time() < from || tx->time() > to) continue;
            const bool fromBank = ofBank(tx->fromNumber()), toBank = ofBank(tx->toNumber());
            if (!fromBank && !toBank) continue;
            if (tx->status() == TxStatus::Rejected) { if (fromBank) ++rejected; continue; }
            if (tx->status() != TxStatus::Done) continue;
            rows.push_back(tx);
            auto& day = perDay[util::startOfDay(tx->time())];
            ++day.count;
            day.sum += tx->amount();
            auto add = [&](Summary& s, Money fee) { ++s.count; s.sum += tx->amount(); s.fees += fee; };
            switch (tx->kind()) {
            case TxKind::CashDeposit: add(deposits, Money(0)); break;
            case TxKind::CashWithdrawal: add(withdrawals, Money(0)); break;
            default:
                if (fromBank) { add(out, tx->fee()); if (!toBank) add(interOut, tx->fee()); }
                if (toBank) { add(in, Money(0)); if (!fromBank) add(interIn, Money(0)); }
            }
        }
        Table days({ "Дата", "Операций", "Оборот, BYN" });
        days.setAlign(1, Table::Align::Right);
        days.setAlign(2, Table::Align::Right);
        for (const auto& kv : perDay) {
            days.addRow({ util::formatDate(kv.first), std::to_string(kv.second.count), kv.second.sum.str() });
        }

        Table sum({ "Показатель", "Кол-во", "Сумма, BYN" });
        sum.setAlign(1, Table::Align::Right);
        sum.setAlign(2, Table::Align::Right);
        sum.addRow({ "Исходящие переводы клиентов", std::to_string(out.count), out.sum.str() });
        sum.addRow({ "   из них в другие банки", std::to_string(interOut.count), interOut.sum.str() });
        sum.addRow({ "Входящие переводы клиентам", std::to_string(in.count), in.sum.str() });
        sum.addRow({ "   из них из других банков", std::to_string(interIn.count), interIn.sum.str() });
        sum.addRow({ "Внесение наличных", std::to_string(deposits.count), deposits.sum.str() });
        sum.addRow({ "Снятие наличных", std::to_string(withdrawals.count), withdrawals.sum.str() });
        sum.addRow({ "Комиссии, удержанные с клиентов", std::to_string(out.count), out.fees.str() });
        sum.addRow({ "Отклонённые операции клиентов", std::to_string(rejected), "" });

        std::ostringstream o;
        o << banner("ОТЧЁТ ОБ ОПЕРАЦИЯХ БАНКА");
        o << "Банк:   " << bank->name() << " (" << bank->code() << ")\n"
            << "Период: " << period(from, to) << "\n\n"
            << "Сводка\n" << sum.render() << "\nОбороты по дням\n" << days.render()
            << "\nВыполненные операции\n" << journalTable(db, rows).render(24);
        return o.str();
    }

    // Формирует сводный отчёт по всей платёжной системе за выбранный период.
    std::string ReportService::systemSummary(const storage::Database& db, std::time_t from, std::time_t to) {
        struct BankRow { Summary out, in; int rejected = 0; };
        std::map<int, BankRow> perBank;
        for (const auto& kv : db.banks.items()) perBank[kv.first];
        std::map<std::string, int> reasons;
        int done = 0, inter = 0, cashOps = 0;
        Money total(0), fees(0);
        auto bankOf = [&](const std::string& n) -> int {
            auto a = db.accounts.find(n);
            return a ? a->bankId() : 0;
            };
        for (const auto& tx : db.journal) {
            if (tx->time() < from || tx->time() > to) continue;
            if (!tx->isTransfer()) { if (tx->status() == TxStatus::Done) ++cashOps; continue; }
            const int fb = bankOf(tx->fromNumber()), tb = bankOf(tx->toNumber());
            if (tx->status() == TxStatus::Rejected) {
                ++perBank[fb].rejected;
                ++reasons[tx->reason().empty() ? std::string("не указана") : tx->reason()];
                continue;
            }
            if (tx->status() != TxStatus::Done) continue;
            ++done;
            total += tx->amount();
            fees += tx->fee();
            if (fb != tb) ++inter;
            ++perBank[fb].out.count;
            perBank[fb].out.sum += tx->amount();
            perBank[fb].out.fees += tx->fee();
            ++perBank[tb].in.count;
            perBank[tb].in.sum += tx->amount();
        }

        Table t({ "Банк", "Исх., шт", "Исх., BYN", "Вх., шт", "Вх., BYN", "Отклонено", "Комиссии" });
        for (std::size_t c = 1; c < 7; ++c) t.setAlign(c, Table::Align::Right);
        for (const auto& kv : perBank) {
            auto bank = db.banks.find(kv.first);
            if (!bank) continue;
            const auto& r = kv.second;
            t.addRow({
                bank->name(), std::to_string(r.out.count), r.out.sum.str(),
                std::to_string(r.in.count), r.in.sum.str(), std::to_string(r.rejected), r.out.fees.str()
                });
        }

        std::vector<std::pair<std::string, int>> rs(reasons.begin(), reasons.end());
        std::sort(rs.begin(), rs.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        Table rt({ "Причина отказа", "Количество" });
        rt.setAlign(1, Table::Align::Right);
        for (const auto& r : rs) rt.addRow({ r.first, std::to_string(r.second) });

        std::ostringstream o;
        o << banner("СВОДНЫЙ ОТЧЁТ ПЛАТЁЖНОЙ СИСТЕМЫ");
        o << "Период: " << period(from, to) << "\n\n"
            << "Банков-участников: " << db.banks.size() << ", клиентов: " << db.clients.size()
            << ", счетов: " << db.accounts.size() << ", привязок телефонов: " << db.bindings.size() << "\n"
            << "Выполнено переводов: " << done << " на сумму " << total.str() << " BYN (межбанковских: " << inter << ")\n"
            << "Комиссионный доход: " << fees.str() << " BYN\n"
            << "Кассовых операций: " << cashOps << "\n\n"
            << "Обороты по банкам\n" << t.render() << "\nПричины отказов\n" << rt.render();
        return o.str();
    }

    // Формирует отчёт по текущей выборке журнала операций.
    std::string ReportService::journalReport(const storage::Database& db, const TxList& list, const std::string& title,
        const std::string& filterDescription) {
        std::ostringstream o;
        o << banner(title) << "Фильтр: " << filterDescription << "\nЗаписей: " << list.size() << "\n\n"
            << journalTable(db, list).render(24);
        return o.str();
    }

    // Сохраняет готовый текст отчёта в каталог reports и возвращает путь к файлу.
    std::filesystem::path ReportService::save(const std::filesystem::path& dir, const std::string& baseName,
        const std::string& content) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const auto path = dir / (baseName + "_" + util::fileTimestamp() + ".txt");
        storage::atomicWrite(path, std::ios::out, [&](std::ostream& os) { os << content; });
        return path;
    }
} // namespace sbp::service