#pragma once
#include <array>
#include <cstdint>
#include <ctime>
#include <istream>
#include <ostream>
#include <string>
#include <vector>
#include "exc.h"

namespace sbp::util {
    // Записывает тривиальный тип (число, байт и т.д.) в бинарный поток.
    template <class T>
    void writePod(std::ostream& os, const T& value) {
        os.write(reinterpret_cast<const char*>(&value), static_cast<std::streamsize>(sizeof(T)));
        if (!os) throw exc::StorageError("Ошибка записи в бинарный поток");
    }

    // Считывает тривиальный тип из бинарного потока с проверкой состояния потока.
    template <class T>
    T readPod(std::istream& is) {
        T value{};
        is.read(reinterpret_cast<char*>(&value), static_cast<std::streamsize>(sizeof(T)));
        if (!is) throw exc::StorageError("Неожиданный конец бинарного файла или ошибка чтения");
        return value;
    }

    // Записывает строку с предварительным сохранением её длины.
    inline void writeString(std::ostream& os, const std::string& s) {
        writePod<std::uint32_t>(os, static_cast<std::uint32_t>(s.size()));
        if (!s.empty()) {
            os.write(s.data(), static_cast<std::streamsize>(s.size()));
            if (!os) throw exc::StorageError("Ошибка записи строки в бинарный поток");
        }
    }

    // Считывает строку из бинарного потока с проверкой разумного ограничения длины.
    inline std::string readString(std::istream& is) {
        const std::uint32_t len = readPod<std::uint32_t>(is);
        if (len > (1u << 20)) throw exc::StorageError("Повреждённый бинарный файл: слишком длинная строка");
        std::string s(len, '\0');
        if (len > 0) {
            is.read(&s[0], static_cast<std::streamsize>(len));
            if (!is) throw exc::StorageError("Неожиданный конец бинарного файла (строка)");
        }
        return s;
    }

    namespace console {
        enum class Color { Default, Red, Green, Yellow, Blue, Magenta, Cyan, Gray, Bold };

        void init();
        bool colorEnabled();
        std::string paint(const std::string& text, Color color);
        void title(const std::string& text);
        void section(const std::string& text);
        void ok(const std::string& text);
        void error(const std::string& text);
        void warn(const std::string& text);
        void info(const std::string& text);
        void hr(std::size_t width = 60);
        std::string readHidden(const std::string& prompt);
    } // namespace console

    // Кольцевой буфер строк в динамической памяти с реализацией «правила пяти».
    class LogBuffer {
    public:
        explicit LogBuffer(std::size_t capacity = 100);
        LogBuffer(const LogBuffer& other);
        LogBuffer(LogBuffer&& other) noexcept;
        LogBuffer& operator=(const LogBuffer& other);
        LogBuffer& operator=(LogBuffer&& other) noexcept;
        ~LogBuffer();

        void push(const std::string& line);
        std::size_t size() const { return count_; }
        std::size_t capacity() const { return capacity_; }
        std::vector<std::string> last(std::size_t n) const;
        friend std::ostream& operator<<(std::ostream& os, const LogBuffer& b);
    private:
        std::string* data_;
        std::size_t capacity_;
        std::size_t head_;
        std::size_t count_;
    };

    // Реализация хеш-функции SHA-256 для безопасного хранения паролей с солью.
    class Sha256 {
    public:
        Sha256();
        void update(const std::uint8_t* data, std::size_t len);
        void update(const std::string& s);
        std::array<std::uint8_t, 32> digest();
        static std::string hex(const std::string& data);
    private:
        void transform(const std::uint8_t block[64]);
        std::uint32_t h_[8];
        std::uint64_t totalBits_;
        std::uint8_t buffer_[64];
        std::size_t bufLen_;
    };

    // Форматированная текстовая таблица с учётом символов UTF-8.
    class Table {
    public:
        enum class Align { Left, Right };
        explicit Table(const std::vector<std::string>& headers);
        void addRow(const std::vector<std::string>& row);
        void setAlign(std::size_t column, Align a);
        std::size_t rowCount() const { return rows_.size(); }
        bool empty() const { return rows_.empty(); }
        std::string render(std::size_t maxColumnWidth = 40) const;
        friend std::ostream& operator<<(std::ostream& os, const Table& t);
    private:
        std::vector<std::string> headers_;
        std::vector<std::vector<std::string>> rows_;
        std::vector<Align> align_;
    };

    // Работа с UTF-8 и строками.
    std::u32string decodeUtf8(const std::string& s);
    std::string encodeUtf8(const std::u32string& s);
    std::size_t utf8Length(const std::string& s);
    std::string toLowerUtf8(const std::string& s);
    bool containsCI(const std::string& haystack, const std::string& needle);
    std::string trim(const std::string& s);
    std::string repeat(const std::string& s, std::size_t n);
    std::string padRight(const std::string& s, std::size_t width);
    std::string padLeft(const std::string& s, std::size_t width);
    std::string center(const std::string& s, std::size_t width);
    std::string truncate(const std::string& s, std::size_t width);

    // Экранирование и разбор полей записи (разделитель ';').
    std::string escapeField(const std::string& s);
    std::string unescapeField(const std::string& s);
    std::string joinFields(const std::vector<std::string>& fields);
    std::vector<std::string> splitFields(const std::string& line);

    // Преобразование строк в числа с проверкой ошибок.
    int parseInt(const std::string& s, const std::string& what);
    long long parseLongLong(const std::string& s, const std::string& what);
    double parseDouble(const std::string& s, const std::string& what);

    // Форматирование и разбор даты/времени.
    std::time_t now();
    std::string formatDateTime(std::time_t t);
    std::string formatShortDateTime(std::time_t t);
    std::string formatDate(std::time_t t);
    bool tryParseDate(const std::string& s, std::time_t& out);
    std::time_t startOfDay(std::time_t t);
    std::string fileTimestamp();

    // Проверки формата данных и формирование масок.
    std::string normalizePhone(const std::string& input);
    bool isValidLogin(const std::string& s);
    bool isValidFullName(const std::string& s);
    bool isValidBankCode(const std::string& s);
    bool isValidBankName(const std::string& s);
    bool isValidIban(const std::string& s);
    std::string makeIban(const std::string& bankCode, long long serial);
    bool isStrongPassword(const std::string& s, std::string* reason = nullptr);
    std::string shortName(const std::string& fullName);
    std::string maskedName(const std::string& fullName);
} // namespace sbp::util