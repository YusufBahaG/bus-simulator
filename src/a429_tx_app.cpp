#include <iostream>
#include <thread>
#include <string>
#include <fstream>
#include <random>
#include <vector>
#include <chrono>
#include <csignal>
#include <atomic>
#include "UdpBus.h"
#include "Arinc429Layer.h"
#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace {
    std::atomic<bool> g_running{true};

    void handleShutdownSignal(int) {
        g_running = false;
    }

    uint8_t parseOctalLabel(int rawDigits) {
        std::string digitStr = std::to_string(rawDigits);
        bool validOctal = rawDigits >= 0;
        for (char c : digitStr) {
            if (c < '0' || c > '7') { validOctal = false; break; }
        }

        if (!validOctal) {
            std::cout << "[UYARI] label_octal degeri (" << rawDigits
                       << ") gecerli bir oktal sayi degil (0-7 disi rakam var), 0 kullanilacak." << std::endl;
            return 0;
        }

        int parsed = std::stoi(digitStr, nullptr, 8);
        if (parsed > 0xFF) {
            // "& 0xFF" bir CLAMP degil, bitwise AND'dir - orn. 400 oktal
            // (256 decimal) icin sonuc 255 degil 0 olurdu (256 & 0xFF = 0),
            // yani sessizce farkli/beklenmedik bir label'a donusurdu. Bu
            // yuzden clamp/maskeleme yerine degeri tamamen reddediyoruz.
            std::cout << "[UYARI] label_octal degeri (" << rawDigits << " -> oktal " << parsed
                       << ") 8 bitlik label alanina (0-377 oktal) sigmiyor, 0 kullanilacak." << std::endl;
            return 0;
        }
        return static_cast<uint8_t>(parsed);
    }
}

struct A429Word {
    std::string name;
    uint8_t label;
    int minValue;
    int maxValue;
};

struct A429TxConfig {
    int txId = 1;
    std::string unitName = "DEFAULT_TX";
    std::string busIp = "127.0.0.1";
    int busPort = 8080;
    int transmitIntervalMs = 200;
    uint8_t sdi = 0;

    double ssmFaultRatePercent = 0.0;
    double parityErrorRatePercent = 0.0;

    std::vector<A429Word> words;
};

A429TxConfig loadConfiguration(const std::string& filename) {
    A429TxConfig config;
    std::ifstream file(filename);

    if (!file.is_open()) {
        std::cerr << "[UYARI] " << filename << " bulunamadi! Uygulama varsayilanlarla calisacak." << std::endl;
        return config;
    }

    try {
        json j;
        file >> j;

        if (j.contains("device_info")) {
            config.txId = j["device_info"].value("tx_id", 1);
            config.unitName = j["device_info"].value("unit_name", "DEFAULT_TX");
            config.sdi = static_cast<uint8_t>(j["device_info"].value("sdi", 0)) & 0x3;
        }

        if (j.contains("network_config")) {
            config.busIp = j["network_config"].value("bus_ip", "127.0.0.1");
            config.busPort = j["network_config"].value("bus_port", 8080);
            config.transmitIntervalMs = j["network_config"].value("transmit_interval_ms", 200);
        }

        if (j.contains("simulation_parameters")) {
            config.ssmFaultRatePercent = j["simulation_parameters"].value("ssm_fault_rate_percent", 0.0);
            config.parityErrorRatePercent = j["simulation_parameters"].value("parity_error_rate_percent", 0.0);
        }

        if (j.contains("arinc429_words")) {
            for (const auto& item : j["arinc429_words"]) {
                A429Word word;
                word.name = item.value("name", "Unknown");
                word.label = parseOctalLabel(item.value("label_octal", 0));
                word.minValue = item.value("min_value", 0);
                word.maxValue = item.value("max_value", 100);
                config.words.push_back(word);
            }
        }
        std::cout << "[BILGI] Konfigurasyon basariyla yuklendi: " << filename << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "[HATA] JSON parse hatasi: " << e.what() << std::endl;
    }

    return config;
}

int main(int argc, char* argv[]) {
    std::signal(SIGINT, handleShutdownSignal);
    std::signal(SIGTERM, handleShutdownSignal);

    std::string configFile = "a429_config.json";
    if (argc > 1) {
        configFile = argv[1];
    }

    A429TxConfig config = loadConfiguration(configFile);

    if (config.transmitIntervalMs <= 0) {
        std::cout << "[UYARI] transmit_interval_ms gecersiz (" << config.transmitIntervalMs
                   << "). Varsayilan 200 ms kullanilacak." << std::endl;
        config.transmitIntervalMs = 200;
    }

    std::cout << "==================================================" << std::endl;
    std::cout << " ARINC 429 TRANSMITTER (Tx)" << std::endl;
    std::cout << " Birlik Adi   : " << config.unitName << std::endl;
    std::cout << " Tx ID        : " << config.txId << std::endl;
    std::cout << " SDI          : " << static_cast<int>(config.sdi) << std::endl;
    std::cout << " Yayin Hizi   : " << config.transmitIntervalMs << " ms" << std::endl;
    std::cout << " SSM Hata     : %" << config.ssmFaultRatePercent << std::endl;
    std::cout << " Parite Hata  : %" << config.parityErrorRatePercent << std::endl;
    std::cout << " Parametreler : " << config.words.size() << " adet yuklendi." << std::endl;
    std::cout << "==================================================\n" << std::endl;

    UdpBus bus(config.busIp, config.busPort);

    std::random_device rd;
    std::mt19937 gen(rd() + config.txId);
    std::uniform_real_distribution<double> err_dis(0.0, 100.0);
    std::uniform_int_distribution<int> ssmFaultPick(0, 2);

    std::cout << "[BILGI] Yayin basliyor... (Durdurmak icin Ctrl+C)\n" << std::endl;

    while (g_running) {
        for (const auto& word : config.words) {
            std::uniform_int_distribution<int> dist(word.minValue, word.maxValue);
            int generatedData = dist(gen);

            Arinc429Ssm ssm = Arinc429Ssm::NORMAL_OPERATION;
            if (config.ssmFaultRatePercent > 0.0 && err_dis(gen) < config.ssmFaultRatePercent) {
                switch (ssmFaultPick(gen)) {
                    case 0: ssm = Arinc429Ssm::FAILURE_WARNING; break;
                    case 1: ssm = Arinc429Ssm::NO_COMPUTED_DATA; break;
                    default: ssm = Arinc429Ssm::FUNCTIONAL_TEST; break;
                }
            }

            bool parityCorrupted = (config.parityErrorRatePercent > 0.0 && err_dis(gen) < config.parityErrorRatePercent);

            std::string packet = Arinc429Layer::encode(config.txId, word.label, config.sdi, generatedData, ssm, parityCorrupted);
            bus.sendData(packet);

            char logBuffer[160];
            snprintf(logBuffer, sizeof(logBuffer), "[Tx_%d GONDERDI] %-12s (Label: %03o, SDI: %d) -> Deger: %d [%s]%s",
                     config.txId, word.name.c_str(), word.label, config.sdi, generatedData,
                     Arinc429Layer::ssmToString(ssm).c_str(),
                     parityCorrupted ? " [PARITE BOZULDU]" : "");
            std::cout << logBuffer << std::endl;
        }

        std::cout << "--------------------------------------------------" << std::endl;
        std::this_thread::sleep_for(std::chrono::milliseconds(config.transmitIntervalMs));
    }

    std::cout << "[BILGI] Kapatma sinyali alindi, Tx durduruluyor..." << std::endl;
    return 0;
}
