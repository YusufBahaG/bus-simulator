#include <iostream>
#include <thread>
#include <string>
#include <fstream>
#include <random>
#include <vector>
#include <cstdlib>
#include <csignal>
#include <atomic>
#include "UdpBus.h"
#include "DataLinkLayer.h"
#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace {
    std::atomic<bool> g_running{true};

    void handleShutdownSignal(int) {
        g_running = false;
    }
}

struct RtConfig {
    std::string unitName = "DEFAULT_RT";
    int rtAddress = 5;
    std::string busIp = "127.0.0.1";
    int busPort = 8080;
    int responseDelayMs = 40;
    
    double payloadErrorRatePercent = 0.0;
    double formatErrorRatePercent = 0.0;
    double dropRatePercent = 0.0;
    double statusErrorRatePercent = 0.0;

    int wordCountMin = 1;
    int wordCountMax = 1;

    std::vector<int> activeSubaddresses = {1};
};

RtConfig loadConfiguration(const std::string& filename) {
    RtConfig config;
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cout << "[UYARI] " << filename << " bulunamadi! Varsayilan degerler kullanilacak." << std::endl;
        return config;
    }

    try {
        json j;
        file >> j;

        if (j.contains("device_info")) {
            config.unitName = j["device_info"].value("unit_name", "DEFAULT_RT");
            config.rtAddress = j["device_info"].value("rt_address", 5);
        }
        if (j.contains("network_config")) {
            config.busIp = j["network_config"].value("bus_ip", "127.0.0.1");
            config.busPort = j["network_config"].value("bus_port", 8080);
        }
        if (j.contains("simulation_parameters")) {
            config.responseDelayMs = j["simulation_parameters"].value("response_delay_ms", 40);
            
            config.payloadErrorRatePercent = j["simulation_parameters"].value("payload_error_rate_percent", 0.0);
            config.formatErrorRatePercent = j["simulation_parameters"].value("format_error_rate_percent", 0.0);
            config.dropRatePercent = j["simulation_parameters"].value("drop_rate_percent", 0.0);
            config.statusErrorRatePercent = j["simulation_parameters"].value("status_error_rate_percent", 0.0);

            config.wordCountMin = j["simulation_parameters"].value("word_count_min", 1);
            config.wordCountMax = j["simulation_parameters"].value("word_count_max", 1);

            // Once ikisini de BAGIMSIZ olarak [1,32] araligina clampliyoruz;
            // min>max duzeltmesi ancak bundan SONRA yapiliyor. Aksi halde
            // (orn. word_count_min=50 verilirse) min>max duzeltmesi, max'i
            // daha once clamplanmis 32 degerinden tekrar 50'ye cikarip
            // clamp'i etkisiz hale getirebiliyordu.
            if (config.wordCountMin < 1) config.wordCountMin = 1;
            if (config.wordCountMin > 32) {
                std::cout << "[UYARI] word_count_min degeri 32'yi asamaz, 32 kullanilacak." << std::endl;
                config.wordCountMin = 32;
            }
            if (config.wordCountMax < 1) config.wordCountMax = 1;
            if (config.wordCountMax > 32) {
                std::cout << "[UYARI] word_count_max degeri 32'yi asamaz (gercek 1553'te bir transferde en fazla 32 kelime tasinir), 32 kullanilacak." << std::endl;
                config.wordCountMax = 32;
            }
            if (config.wordCountMin > config.wordCountMax) {
                std::cout << "[UYARI] word_count_min, word_count_max'tan buyuk; ikisi de " << config.wordCountMin << " yapilacak." << std::endl;
                config.wordCountMax = config.wordCountMin;
            }

            if (j["simulation_parameters"].contains("active_subaddresses")) {
                config.activeSubaddresses = j["simulation_parameters"]["active_subaddresses"].get<std::vector<int>>();
            }
        }
        std::cout << "[BILGI] Konfigurasyon basariyla yuklendi: " << filename << std::endl;
    } catch (const std::exception& e) {
        std::cout << "[HATA] JSON parse hatasi: " << e.what() << " | Varsayilanlar kullanilacak." << std::endl;
    }

    return config;
}

int main(int argc, char* argv[]) {
    std::signal(SIGINT, handleShutdownSignal);
    std::signal(SIGTERM, handleShutdownSignal);

    std::string configFile = "rt_config.json";
    if (argc > 1) {
        configFile = argv[1];
    }

    RtConfig config = loadConfiguration(configFile);

    std::cout << "==================================================" << std::endl;
    std::cout << " Birlik Adi   : " << config.unitName << std::endl;
    std::cout << " RT Adresi    : " << config.rtAddress << std::endl;
    std::cout << " Payload Hata : %" << config.payloadErrorRatePercent << std::endl;
    std::cout << " Format Hata  : %" << config.formatErrorRatePercent << std::endl;
    std::cout << " Drop/Timeout : %" << config.dropRatePercent << std::endl;
    std::cout << " Status Hata  : %" << config.statusErrorRatePercent << std::endl;
    std::cout << " Word Count   : " << config.wordCountMin << "-" << config.wordCountMax << " (rastgele)" << std::endl;
    std::cout << "==================================================\n" << std::endl;

    UdpBus bus(config.busIp, config.busPort);

    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint16_t> dis(0x1000, 0x9FFF);
    std::uniform_real_distribution<double> err_dis(0.0, 100.0);

    bus.setReceiveCallback([&config, &bus, &gen, &dis, &err_dis](const std::string& raw_data) {
        auto msg = DataLinkLayer::decode(raw_data);
        if (!msg.isValid) return;

        if (msg.type == WordType::COMMAND && msg.rtAddress == config.rtAddress) {
            
            bool subAddrAllowed = false;
            for (int sa : config.activeSubaddresses) {
                if (sa == msg.subAddress) {
                    subAddrAllowed = true;
                    break;
                }
            }

            if (!subAddrAllowed) return;

            if (config.dropRatePercent > 0.0 && err_dis(gen) < config.dropRatePercent) {
                std::cout << "[RT_" << config.rtAddress << " KRITIK HATA] Sinyal kaybi! Paket dusuruldu, BC'ye cevap verilmeyecek." << std::endl;
                return; 
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(config.responseDelayMs));

            bool statusErrorInjected = (config.statusErrorRatePercent > 0.0 && err_dis(gen) < config.statusErrorRatePercent);

            std::string statusPacket = DataLinkLayer::encodeStatus(config.rtAddress, false, statusErrorInjected);
            bus.sendData(statusPacket);

            if (statusErrorInjected) {
                std::cout << "[RT_" << config.rtAddress << " UYARI] Status Word'de Hata Biti Set Edildi! (RT kendi arizasini bildiriyor)" << std::endl;
            }

            if (msg.trBit == 1) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                int wc = (msg.wordCount > 0) ? msg.wordCount : 1;

                for (int i = 0; i < wc; ++i) {
                    uint16_t sensorData = dis(gen);
                    uint16_t originalData = sensorData;
                    bool payloadCorrupted = false;

                    if (config.payloadErrorRatePercent > 0.0 && err_dis(gen) < config.payloadErrorRatePercent) {
                        sensorData = sensorData ^ 0xFFFF;
                        payloadCorrupted = true;
                    }

                    std::string dataPacket = DataLinkLayer::encodeData(config.rtAddress, sensorData, static_cast<uint16_t>(i), static_cast<uint16_t>(wc));

                    if (payloadCorrupted) {
                        try {
                            json j = json::parse(dataPacket);
                            j["parityError"] = true;
                            dataPacket = j.dump();
                        } catch (const std::exception&) {
                            std::cout << "[RT UYARI] Parity bayragi JSON'a eklenemedi!" << std::endl;
                        }
                    }

                    bool formatCorrupted = false;
                    if (config.formatErrorRatePercent > 0.0 && err_dis(gen) < config.formatErrorRatePercent) {
                        // JSON'un kapanis '}' karakterini bozuyoruz. Ortadaki
                        // sabit bir bayti degistirmek (orn. dataPacket[5])
                        // genelde bir anahtar isminin icine denk geliyor ve
                        // JSON hala gecerli kaliyor (parse basarili oluyor,
                        // hicbir sey "bozulmus" olmuyor); kapanis parantezini
                        // bozmak ise parse'in gercekten basarisiz olmasini
                        // garanti eder.
                        if (!dataPacket.empty()) {
                            dataPacket.back() = '#';
                            formatCorrupted = true;
                        }
                    }

                    bus.sendData(dataPacket);

                    std::string wordTag = (wc > 1) ? (" (Word " + std::to_string(i + 1) + "/" + std::to_string(wc) + ")") : "";

                    if (formatCorrupted) {
                        std::cout << "[RT_" << config.rtAddress << " UYARI] Format Bozuldu!" << wordTag << " (BC bu paketi parse edemeyecek)" << std::endl;
                    } else if (payloadCorrupted) {
                        std::cout << "[RT_" << config.rtAddress << " UYARI] Payload Bozuldu!" << wordTag << " Orijinal: 0x"
                                  << std::hex << originalData << " -> Giden: 0x" << sensorData << std::dec << std::endl;
                    } else {
                        std::cout << "[RT_" << config.rtAddress << " GONDERDI]" << wordTag << " Data: 0x"
                                  << std::hex << sensorData << std::dec << std::endl;
                    }

                    if (i < wc - 1) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                }
                std::cout << "---------------------------------------" << std::endl;
            }
        }
    });

    bus.startListening();

    std::mt19937 announceGen(rd());
    std::uniform_int_distribution<int> wordCountDist(config.wordCountMin, config.wordCountMax);

    while (g_running) {
        json announce;
        announce["protocol"] = "RT_ANNOUNCE";
        announce["rt_address"] = config.rtAddress;
        announce["active_subaddresses"] = config.activeSubaddresses;
        announce["word_count"] = wordCountDist(announceGen);
        bus.sendData(announce.dump());
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    std::cout << "[BILGI] Kapatma sinyali alindi, RT durduruluyor..." << std::endl;
    bus.stop();
    return 0;
}