#include "util.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <regex>
#include <sstream>

#ifdef _WIN32
#define NOMINMAX
#include <io.h>
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace sbp::util {
    namespace console {
        namespace {
            bool g_color = false;
        }

        // Настраивает кодировку консоли и поддержку цветного вывода ANSI.
        void init() {
            std::ios::sync_with_stdio(true);
#ifdef _WIN32
            SetConsoleOutputCP(CP_UTF8);
            SetConsoleCP(CP_UTF8);
            bool vt = false;
            HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
            DWORD mode = 0;
            if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
                vt = SetConsoleMode(h, mode | 0x0004) != 0;
            }
            g_color = vt && _isatty(_fileno(stdout));
#else
            const char* term = std::getenv("TERM");
            g_color = isatty(STDOUT_FILENO) && term && std::string(term) != "dumb";
#endif
        }

        // Возвращает признак включённой подсветки в консоли.
        bool colorEnabled() { return g_color; }

        // Оборачивает текст в ANSI-коды выбранного цвета, если подсветка активна.
        std::string paint(const std::string& text, Color c) {
            if (!g_color || c == Color::Default) return text;
            int code = 0;
            switch (c) {
            case Color::Red: code = 31; break;
            case Color::Green: code = 32; break;
            case Color::Yellow: code = 33; break;
            case Color::Blue: code = 34; break;
            case Color::Magenta: code = 35; break;
            case Color::Cyan: code = 36; break;
            case Color::Gray: code = 90; break;
            case Color::Bold: code = 1; break;
            default: break;
            }
            return "\033[" + std::to_string(code) + "m" + text + "\033[0m";
        }

        // Печатает заголовок экрана в двойной рамке.
        void title(const std::string& text) {
            const std::size_t w = std::max<std::size_t>(utf8Length(text) + 6, 44);
            std::cout << '\n'
                << paint("╔" + repeat("═", w) + "╗", Color::Cyan) << '\n'
                << paint("║", Color::Cyan) << paint(center(text, w), Color::Bold) << paint("║", Color::Cyan) << '\n'
                << paint("╚" + repeat("═", w) + "╝", Color::Cyan) << '\n';
        }

        // Печатает заголовок раздела.
        void section(const std::string& text) {
            std::cout << '\n' << paint("▌ " + text, Color::Cyan) << '\n';
        }

        // Выводит сообщение об успешном действии.
        void ok(const std::string& text) { std::cout << paint("✔ " + text, Color::Green) << '\n'; }

        // Выводит сообщение об ошибке.
        void error(const std::string& text) { std::cout << paint("✖ " + text, Color::Red) << '\n'; }

        // Выводит предупреждение.
        void warn(const std::string& text) { std::cout << paint("! " + text, Color::Yellow) << '\n'; }

        // Выводит информационную строку.
        void info(const std::string& text) { std::cout << paint("• " + text, Color::Gray) << '\n'; }

        // Печатает горизонтальную разделительную линию.
        void hr(std::size_t width) { std::cout << paint(repeat("─", width), Color::Gray) << '\n'; }

        // Считывает строку (например, пароль) без отображения символов на экране.
        std::string readHidden(const std::string& prompt) {
            std::cout << prompt << std::flush;
            std::string s;
#ifdef _WIN32
            HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
            DWORD mode = 0;
            const bool tty = GetConsoleMode(h, &mode) != 0;
            if (tty) SetConsoleMode(h, mode & ~ENABLE_ECHO_INPUT);
            const bool okRead = static_cast<bool>(std::getline(std::cin, s));
            if (tty) { SetConsoleMode(h, mode); std::cout << '\n'; }
#else
            termios oldt{};
            const bool tty = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &oldt) == 0;
            if (tty) {
                termios newt = oldt;
                newt.c_lflag &= ~static_cast<tcflag_t>(ECHO);
                tcsetattr(STDIN_FILENO, TCSANOW, &newt);
            }
            const bool okRead = static_cast<bool>(std::getline(std::cin, s));
            if (tty) { tcsetattr(STDIN_FILENO, TCSANOW, &oldt); std::cout << '\n'; }
#endif
            if (!okRead) throw exc::ExitSignal("Ввод данных завершён.");
            if (!s.empty() && s.back() == '\r') s.pop_back();
            return s;
        }
    } // namespace console

    // Создаёт кольцевой буфер заданной вместимости в динамической памяти.
    LogBuffer::LogBuffer(std::size_t capacity)
        : data_(new std::string[capacity ? capacity : 1]),
        capacity_(capacity ? capacity : 1),
        head_(0),
        count_(0) {
    }

    // Конструктор копирования: создаёт независимую копию динамического массива.
    LogBuffer::LogBuffer(const LogBuffer& o)
        : data_(new std::string[o.capacity_]),
        capacity_(o.capacity_),
        head_(o.head_),
        count_(o.count_) {
        for (std::size_t i = 0; i < capacity_; ++i) data_[i] = o.data_[i];
    }

    // Конструктор перемещения: забирает указатель у временного объекта без лишнего копирования.
    LogBuffer::LogBuffer(LogBuffer&& o) noexcept
        : data_(o.data_), capacity_(o.capacity_), head_(o.head_), count_(o.count_) {
        o.data_ = nullptr;
        o.capacity_ = 0;
        o.head_ = 0;
        o.count_ = 0;
    }

    // Оператор копирующего присваивания с защитой от самоприсваивания.
    LogBuffer& LogBuffer::operator=(const LogBuffer& o) {
        if (this != &o) {
            std::string* nextData = new std::string[o.capacity_];
            for (std::size_t i = 0; i < o.capacity_; ++i) nextData[i] = o.data_[i];
            delete[] data_;
            data_ = nextData;
            capacity_ = o.capacity_;
            head_ = o.head_;
            count_ = o.count_;
        }
        return *this;
    }

    // Оператор перемещающего присваивания: освобождает старую память и переносит ресурсы.
    LogBuffer& LogBuffer::operator=(LogBuffer&& o) noexcept {
        if (this != &o) {
            delete[] data_;
            data_ = o.data_;
            capacity_ = o.capacity_;
            head_ = o.head_;
            count_ = o.count_;
            o.data_ = nullptr;
            o.capacity_ = 0;
            o.head_ = 0;
            o.count_ = 0;
        }
        return *this;
    }

    // Деструктор: освобождает динамический массив строк.
    LogBuffer::~LogBuffer() { delete[] data_; }

    // Добавляет новую строку в буфер; при переполнении затирает самую старую запись.
    void LogBuffer::push(const std::string& line) {
        if (!data_) return;
        if (count_ < capacity_) {
            data_[(head_ + count_) % capacity_] = line;
            ++count_;
        }
        else {
            data_[head_] = line;
            head_ = (head_ + 1) % capacity_;
        }
    }

    // Возвращает последние n записей в хронологическом порядке.
    std::vector<std::string> LogBuffer::last(std::size_t n) const {
        std::vector<std::string> out;
        const std::size_t take = std::min(n, count_);
        for (std::size_t i = count_ - take; i < count_; ++i) {
            out.push_back(data_[(head_ + i) % capacity_]);
        }
        return out;
    }

    // Выводит все сохранённые в буфере строки в поток.
    std::ostream& operator<<(std::ostream& os, const LogBuffer& b) {
        for (const auto& line : b.last(b.count_)) os << line << '\n';
        return os;
    }

    namespace {
        const std::uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
        };

        // Циклический сдвиг вправо 32-битного числа.
        inline std::uint32_t rotr(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    } // namespace

    // Инициализирует начальные константы состояния хеша SHA-256.
    Sha256::Sha256() : totalBits_(0), bufLen_(0) {
        const std::uint32_t init[8] = {
            0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
            0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
        };
        std::memcpy(h_, init, sizeof h_);
        std::memset(buffer_, 0, sizeof buffer_);
    }

    // Обрабатывает один блок из 64 байт (512 бит).
    void Sha256::transform(const std::uint8_t block[64]) {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (std::uint32_t(block[i * 4]) << 24) |
                (std::uint32_t(block[i * 4 + 1]) << 16) |
                (std::uint32_t(block[i * 4 + 2]) << 8) |
                std::uint32_t(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
        std::uint32_t e = h_[4], f = h_[5], g = h_[6], h = h_[7];
        for (int i = 0; i < 64; ++i) {
            std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            std::uint32_t ch = (e & f) ^ (~e & g);
            std::uint32_t t1 = h + S1 + ch + K[i] + w[i];
            std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            std::uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
        h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
    }

    // Добавляет порцию байт в вычисление хеша.
    void Sha256::update(const std::uint8_t* data, std::size_t len) {
        totalBits_ += static_cast<std::uint64_t>(len) * 8;
        for (std::size_t i = 0; i < len; ++i) {
            buffer_[bufLen_++] = data[i];
            if (bufLen_ == 64) { transform(buffer_); bufLen_ = 0; }
        }
    }

    // Добавляет строку в вычисление хеша.
    void Sha256::update(const std::string& s) {
        update(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
    }

    // Завершает вычисление и возвращает 32-байтный дайджест SHA-256.
    std::array<std::uint8_t, 32> Sha256::digest() {
        const std::uint64_t bits = totalBits_;
        const std::uint8_t pad = 0x80;
        update(&pad, 1);
        const std::uint8_t zero = 0;
        while (bufLen_ != 56) update(&zero, 1);
        std::uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
        update(len, 8);
        std::array<std::uint8_t, 32> out{};
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<std::uint8_t>(h_[i] >> (24 - 8 * j));
        }
        return out;
    }

    // Возвращает SHA-256 строки в виде 64-символьной шестнадцатеричной строки.
    std::string Sha256::hex(const std::string& data) {
        Sha256 s;
        s.update(data);
        static const char* digits = "0123456789abcdef";
        std::string r;
        for (std::uint8_t b : s.digest()) {
            r += digits[b >> 4];
            r += digits[b & 15];
        }
        return r;
    }

    // Создаёт таблицу с заданными заголовками столбцов.
    Table::Table(const std::vector<std::string>& headers)
        : headers_(headers), align_(headers_.size(), Align::Left) {
    }

    // Добавляет строку данных, приводя её число ячеек к числу столбцов.
    void Table::addRow(const std::vector<std::string>& row) {
        std::vector<std::string> copy = row;
        copy.resize(headers_.size());
        rows_.push_back(copy);
    }

    // Задаёт выравнивание текста (по левому краю или по правому) для столбца.
    void Table::setAlign(std::size_t column, Align a) {
        if (column < align_.size()) align_[column] = a;
    }

    // Формирует строковое представление таблицы с рамками псевдографики.
    std::string Table::render(std::size_t maxW) const {
        if (rows_.empty()) return "  (нет данных)\n";
        std::vector<std::size_t> w(headers_.size());
        for (std::size_t c = 0; c < headers_.size(); ++c) {
            w[c] = utf8Length(headers_[c]);
            for (const auto& r : rows_) w[c] = std::max(w[c], utf8Length(r[c]));
            w[c] = std::min(w[c], maxW);
        }
        auto line = [&](const char* l, const char* m, const char* r) {
            std::string s = l;
            for (std::size_t c = 0; c < w.size(); ++c) {
                s += repeat("─", w[c] + 2);
                s += (c + 1 == w.size()) ? r : m;
            }
            return s + "\n";
            };
        auto cell = [&](const std::string& text, std::size_t c) {
            const std::string t = truncate(text, w[c]);
            return align_[c] == Align::Right ? padLeft(t, w[c]) : padRight(t, w[c]);
            };
        std::ostringstream out;
        out << line("┌", "┬", "┐") << "│";
        for (std::size_t c = 0; c < w.size(); ++c) out << ' ' << padRight(truncate(headers_[c], w[c]), w[c]) << " │";
        out << "\n" << line("├", "┼", "┤");
        for (const auto& r : rows_) {
            out << "│";
            for (std::size_t c = 0; c < w.size(); ++c) out << ' ' << cell(r[c], c) << " │";
            out << "\n";
        }
        out << line("└", "┴", "┘");
        return out.str();
    }

    // Выводит таблицу в поток вывода.
    std::ostream& operator<<(std::ostream& os, const Table& t) { return os << t.render(); }

    // Декодирует строку UTF-8 в последовательность кодовых точек Unicode (u32string).
    std::u32string decodeUtf8(const std::string& s) {
        std::u32string out;
        for (std::size_t i = 0; i < s.size();) {
            unsigned char c = static_cast<unsigned char>(s[i]);
            char32_t cp = c;
            int extra = 0;
            if (c >= 0xF0) { cp = c & 0x07; extra = 3; }
            else if (c >= 0xE0) { cp = c & 0x0F; extra = 2; }
            else if (c >= 0xC0) { cp = c & 0x1F; extra = 1; }
            ++i;
            for (int k = 0; k < extra && i < s.size(); ++k, ++i) {
                cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
            }
            out.push_back(cp);
        }
        return out;
    }

    // Кодирует кодовые точки Unicode обратно в UTF-8.
    std::string encodeUtf8(const std::u32string& s) {
        std::string out;
        for (char32_t cp : s) {
            if (cp < 0x80) out += static_cast<char>(cp);
            else if (cp < 0x800) {
                out += static_cast<char>(0xC0 | (cp >> 6));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
            else if (cp < 0x10000) {
                out += static_cast<char>(0xE0 | (cp >> 12));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
            else {
                out += static_cast<char>(0xF0 | (cp >> 18));
                out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }
        return out;
    }

    // Возвращает количество видимых символов UTF-8 (а не число байт).
    std::size_t utf8Length(const std::string& s) {
        std::size_t n = 0;
        for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
        return n;
    }

    // Переводит латиницу и кириллицу в нижний регистр.
    std::string toLowerUtf8(const std::string& s) {
        std::u32string u = decodeUtf8(s);
        for (auto& cp : u) {
            if (cp < 0x80) cp = static_cast<char32_t>(std::tolower(static_cast<int>(cp)));
            else if (cp >= 0x410 && cp <= 0x42F) cp += 0x20;
            else if (cp >= 0x400 && cp <= 0x40F) cp += 0x50;
        }
        return encodeUtf8(u);
    }

    // Проверяет вхождение подстроки без учёта регистра.
    bool containsCI(const std::string& haystack, const std::string& needle) {
        return toLowerUtf8(haystack).find(toLowerUtf8(needle)) != std::string::npos;
    }

    // Удаляет пробельные символы в начале и конце строки.
    std::string trim(const std::string& s) {
        std::size_t b = 0, e = s.size();
        while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
        while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
        return s.substr(b, e - b);
    }

    // Повторяет строку n раз.
    std::string repeat(const std::string& s, std::size_t n) {
        std::string r;
        r.reserve(s.size() * n);
        for (std::size_t i = 0; i < n; ++i) r += s;
        return r;
    }

    // Дополняет строку пробелами справа до заданной ширины в символах.
    std::string padRight(const std::string& s, std::size_t w) {
        std::size_t len = utf8Length(s);
        return len >= w ? s : s + std::string(w - len, ' ');
    }

    // Дополняет строку пробелами слева до заданной ширины в символах.
    std::string padLeft(const std::string& s, std::size_t w) {
        std::size_t len = utf8Length(s);
        return len >= w ? s : std::string(w - len, ' ') + s;
    }

    // Центрирует строку по заданной ширине.
    std::string center(const std::string& s, std::size_t w) {
        std::size_t len = utf8Length(s);
        if (len >= w) return s;
        std::size_t left = (w - len) / 2;
        return std::string(left, ' ') + s + std::string(w - len - left, ' ');
    }

    // Обрезает длинную строку и добавляет многоточие «…».
    std::string truncate(const std::string& s, std::size_t w) {
        if (utf8Length(s) <= w) return s;
        std::u32string u = decodeUtf8(s);
        if (w == 0) return "";
        u.resize(w - 1);
        return encodeUtf8(u) + "…";
    }

    // Экранирует разделитель ';' и служебные символы при сохранении поля.
    std::string escapeField(const std::string& s) {
        std::string r;
        for (char c : s) {
            switch (c) {
            case '\\': r += "\\\\"; break;
            case ';':  r += "\\s"; break;
            case '\n': r += "\\n"; break;
            case '\r': break;
            default:   r += c;
            }
        }
        return r;
    }

    // Восстанавливает исходные символы после экранирования.
    std::string unescapeField(const std::string& s) {
        std::string r;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                char n = s[++i];
                if (n == 's') r += ';';
                else if (n == 'n') r += '\n';
                else r += n;
            }
            else {
                r += s[i];
            }
        }
        return r;
    }

    // Объединяет вектор полей в одну строку через ';'.
    std::string joinFields(const std::vector<std::string>& f) {
        std::string r;
        for (std::size_t i = 0; i < f.size(); ++i) {
            if (i) r += ';';
            r += escapeField(f[i]);
        }
        return r;
    }

    // Разбивает строку записи по символу ';'.
    std::vector<std::string> splitFields(const std::string& line) {
        std::vector<std::string> out;
        std::string cur;
        for (char c : line) {
            if (c == ';') { out.push_back(unescapeField(cur)); cur.clear(); }
            else cur += c;
        }
        out.push_back(unescapeField(cur));
        return out;
    }

    // Разбирает целое число типа int с проверкой диапазона и ошибок.
    int parseInt(const std::string& s, const std::string& what) {
        long long v = parseLongLong(s, what);
        if (v < -2147483647LL || v > 2147483647LL) {
            throw exc::DataError("Значение поля «" + what + "» вне допустимого диапазона");
        }
        return static_cast<int>(v);
    }

    // Разбирает целое число типа long long из строки.
    long long parseLongLong(const std::string& s, const std::string& what) {
        const std::string t = trim(s);
        char* end = nullptr;
        errno = 0;
        long long v = std::strtoll(t.c_str(), &end, 10);
        if (t.empty() || *end != '\0' || errno == ERANGE) {
            throw exc::DataError("Некорректное целое число в поле «" + what + "»: '" + s + "'");
        }
        return v;
    }

    // Разбирает вещественное число double (поддерживает запятую и точку).
    double parseDouble(const std::string& s, const std::string& what) {
        std::string t = trim(s);
        std::replace(t.begin(), t.end(), ',', '.');
        char* end = nullptr;
        double v = std::strtod(t.c_str(), &end);
        if (t.empty() || *end != '\0') {
            throw exc::DataError("Некорректное число в поле «" + what + "»: '" + s + "'");
        }
        return v;
    }

    // Переводит метку времени time_t в локальную структуру tm.
    static std::tm toLocal(std::time_t t) {
        std::tm tmv{};
#ifdef _WIN32
        localtime_s(&tmv, &t);
#else
        localtime_r(&t, &tmv);
#endif
        return tmv;
    }

    // Форматирует время по заданному шаблону strftime.
    static std::string fmt(std::time_t t, const char* f) {
        std::tm tmv = toLocal(t);
        char buf[64];
        std::strftime(buf, sizeof buf, f, &tmv);
        return buf;
    }

    // Возвращает текущее системное время.
    std::time_t now() { return std::time(nullptr); }

    // Форматирует дату и время полностью (ДД.ММ.ГГГГ ЧЧ:ММ:СС).
    std::string formatDateTime(std::time_t t) { return fmt(t, "%d.%m.%Y %H:%M:%S"); }

    // Форматирует дату и время в кратком виде (ДД.ММ.ГГ ЧЧ:ММ).
    std::string formatShortDateTime(std::time_t t) { return fmt(t, "%d.%m.%y %H:%M"); }

    // Форматирует только дату (ДД.ММ.ГГГГ).
    std::string formatDate(std::time_t t) { return fmt(t, "%d.%m.%Y"); }

    // Формирует метку времени для имён файлов отчётов и резервных копий.
    std::string fileTimestamp() { return fmt(now(), "%Y%m%d_%H%M%S"); }

    // Пытается разобрать дату формата ДД.ММ.ГГГГ; возвращает true при успехе.
    // Пытается разобрать дату формата ДД.ММ.ГГГГ; возвращает true при успехе.
    bool tryParseDate(const std::string& s, std::time_t& out) {
        const std::string t = trim(s);
        std::istringstream iss(t);
        int d = 0, m = 0, y = 0;
        char dot1 = '\0', dot2 = '\0';
        char extra = '\0';
        if (!(iss >> d >> dot1 >> m >> dot2 >> y) || dot1 != '.' || dot2 != '.' || (iss >> extra)) {
            return false;
        }
        if (y < 1970 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) return false;
        std::tm tmv{};
        tmv.tm_mday = d;
        tmv.tm_mon = m - 1;
        tmv.tm_year = y - 1900;
        tmv.tm_isdst = -1;
        std::time_t r = std::mktime(&tmv);
        if (r == static_cast<std::time_t>(-1) || tmv.tm_mday != d || tmv.tm_mon != m - 1) return false;
        out = r;
        return true;
    }

    // Возвращает начало суток (00:00:00) для указанного момента времени.
    std::time_t startOfDay(std::time_t t) {
        std::tm tmv = toLocal(t);
        tmv.tm_hour = 0;
        tmv.tm_min = 0;
        tmv.tm_sec = 0;
        tmv.tm_isdst = -1;
        return std::mktime(&tmv);
    }

    // Приводит номер телефона к каноническому виду +375XXXXXXXXX или возвращает "".
    std::string normalizePhone(const std::string& input) {
        std::string digits;
        for (char c : input) if (std::isdigit(static_cast<unsigned char>(c))) digits += c;
        if (digits.size() == 11 && digits.rfind("80", 0) == 0) digits = "375" + digits.substr(2);
        if (digits.size() != 12 || digits.rfind("375", 0) != 0) return "";
        const std::string p = "+" + digits;
        static const std::regex re(R"(^\+375(25|29|33|44)\d{7}$)");
        return std::regex_match(p, re) ? p : "";
    }

    // Проверяет корректность логина пользователя.
    bool isValidLogin(const std::string& s) {
        static const std::regex re(R"(^[A-Za-z][A-Za-z0-9_]{2,19}$)");
        return std::regex_match(s, re);
    }

    // Проверяет корректность ФИО (минимум два слова, допустимые символы, длина 5–60).
    bool isValidFullName(const std::string& s) {
        const std::u32string u = decodeUtf8(trim(s));
        if (u.size() < 5 || u.size() > 60) return false;
        int words = 0;
        bool inWord = false;
        for (char32_t c : u) {
            bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0x400 && c <= 0x4FF);
            bool allowed = letter || c == '-' || c == '.' || c == '\'';
            if (c == ' ') { inWord = false; continue; }
            if (!allowed) return false;
            if (!inWord) { ++words; inWord = true; }
        }
        return words >= 2;
    }

    // Проверяет код банка (ровно 4 латинские заглавные буквы).
    bool isValidBankCode(const std::string& s) {
        static const std::regex re(R"(^[A-Z]{4}$)");
        return std::regex_match(s, re);
    }

    // Проверяет название банка (от 2 до 40 символов без управляющих символов).
    bool isValidBankName(const std::string& s) {
        const std::string t = trim(s);
        const std::size_t n = utf8Length(t);
        if (n < 2 || n > 40) return false;
        return std::none_of(t.begin(), t.end(), [](unsigned char c) { return c < 0x20; });
    }

    // Вычисляет контрольный остаток по модулю 97 для проверки номера счёта формата IBAN.
    static int mod97(const std::string& text) {
        int rem = 0;
        for (char c : text) {
            if (std::isdigit(static_cast<unsigned char>(c))) rem = (rem * 10 + (c - '0')) % 97;
            else rem = (rem * 100 + (std::toupper(static_cast<unsigned char>(c)) - 'A' + 10)) % 97;
        }
        return rem;
    }

    // Генерирует номер счёта формата BY.. с контрольными цифрами по стандарту IBAN.
    std::string makeIban(const std::string& bankCode, long long serial) {
        char tail[32];
        std::snprintf(tail, sizeof tail, "%016lld", serial);
        const std::string bban = bankCode + "3012" + tail;
        int check = 98 - mod97(bban + "BY00");
        char cc[16];
        std::snprintf(cc, sizeof cc, "%02d", check);
        return "BY" + std::string(cc) + bban;
    }

    // Проверяет формат и контрольную сумму номера счёта.
    bool isValidIban(const std::string& s) {
        static const std::regex re(R"(^BY\d{2}[A-Z0-9]{4}\d{20}$)");
        if (!std::regex_match(s, re)) return false;
        return mod97(s.substr(4) + s.substr(0, 4)) == 1;
    }

    // Проверяет надёжность пароля (длина 6–64, без пробелов, есть буквы и цифры).
    bool isStrongPassword(const std::string& s, std::string* reason) {
        auto fail = [&](const char* r) { if (reason) *reason = r; return false; };
        if (s.size() < 6 || s.size() > 64) return fail("Пароль должен содержать от 6 до 64 символов");
        if (s.find(' ') != std::string::npos) return fail("Пароль не должен содержать пробелов");
        bool letter = false, digit = false;
        for (unsigned char c : s) {
            letter |= std::isalpha(c) != 0;
            digit |= std::isdigit(c) != 0;
        }
        if (!letter || !digit) return fail("Пароль должен содержать хотя бы одну букву и одну цифру");
        return true;
    }

    // Разбивает полное имя на отдельные слова.
    static std::vector<std::u32string> nameWords(const std::string& full) {
        std::vector<std::u32string> w;
        std::u32string cur;
        for (char32_t c : decodeUtf8(trim(full))) {
            if (c == ' ') { if (!cur.empty()) { w.push_back(cur); cur.clear(); } }
            else cur.push_back(c);
        }
        if (!cur.empty()) w.push_back(cur);
        return w;
    }

    // Формирует краткий вид ФИО: «Иванов И.П.».
    std::string shortName(const std::string& full) {
        auto w = nameWords(full);
        if (w.empty()) return "—";
        std::u32string r = w[0];
        if (w.size() > 1) {
            r += U' ';
            for (std::size_t i = 1; i < w.size() && i < 3; ++i) { r += w[i][0]; r += U'.'; }
        }
        return encodeUtf8(r);
    }

    // Маскирует имя для получателя перевода: «Иван Петрович И.».
    std::string maskedName(const std::string& full) {
        auto w = nameWords(full);
        if (w.size() < 2) return shortName(full);
        std::u32string r;
        for (std::size_t i = 1; i < w.size(); ++i) { r += w[i]; r += U' '; }
        r += w[0][0];
        r += U'.';
        return encodeUtf8(r);
    }
} // namespace sbp::util