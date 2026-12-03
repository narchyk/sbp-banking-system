#pragma once
#include <exception>
#include <string>

namespace sbp::exc {
    // Базовый класс всех исключений платёжной системы; хранит текст ошибки для метода what().
    class BankingException : public std::exception {
    public:
        explicit BankingException(const std::string& message) : message_(message) {}
        const char* what() const noexcept override { return message_.c_str(); }
    private:
        std::string message_;
    };

    // Ошибка данных, формата ввода, лимитов, средств или целостности записей.
    class DataError : public BankingException {
    public:
        using BankingException::BankingException;
    };

    // Ошибка авторизации, прав доступа, блокировки или недоступности участника.
    class AccessError : public BankingException {
    public:
        using BankingException::BankingException;
    };

    // Ошибка чтения/записи файлов, формата данных или резервного копирования.
    class StorageError : public BankingException {
    public:
        using BankingException::BankingException;
    };

    // Служебное исключение для штатного выхода из сеанса или завершения ввода.
    class ExitSignal : public BankingException {
    public:
        using BankingException::BankingException;
    };
} // namespace sbp::exc