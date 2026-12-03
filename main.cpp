#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include "exc.h"
#include "service.h"
#include "ui.h"
#include "util.h"

namespace {
    // Определяет рабочий каталог по аргументу командной строки или текущему каталогу.
    std::filesystem::path resolveBaseDir(int argc, char* argv[]) {
        if (argc > 1 && argv[1] && argv[1][0] != '\0') return std::filesystem::path(argv[1]);
        return std::filesystem::current_path();
    }
} // namespace

// Точка входа: инициализация консоли и центра платежей, загрузка демо-данных и запуск UI.
int main(int argc, char* argv[]) {
    sbp::util::console::init();
    auto& pc = sbp::service::PaymentCenter::instance();
    try {
        const bool firstRun = pc.initialize(resolveBaseDir(argc, argv));
        if (firstRun) {
            sbp::util::console::title("Первый запуск — созданы демонстрационные данные");
            for (const std::string& line : sbp::service::DemoData::seed(pc)) {
                std::cout << "  " << line << '\n';
            }
            sbp::ui::in::pause();
        }
        sbp::ui::App app(pc);
        return app.run();
    }
    catch (const sbp::exc::BankingException& e) {
        sbp::util::console::error(std::string("Критическая ошибка: ") + e.what());
        return 1;
    }
    catch (const std::exception& e) {
        sbp::util::console::error(std::string("Непредвиденная ошибка: ") + e.what());
        return 1;
    }
}