#include <iostream>
#include <thread>
#include <chrono>
#include <vector>
#include <map>
#include <utility>
#include <mutex>
#include <csignal>
#include <atomic>
#include <nlohmann/json.hpp>
#include "UdpBus.h"
#include "DataLinkLayer.h"

using json = nlohmann::json;

namespace {
    std::atomic<bool> g_running{true};

    void handleShutdownSignal(int) {
        g_running = false;
    }

    std::mutex responseMutex; 
    std::map<int, std::chrono::steady_clock::time_point> lastResponseTime;
    std::map<int, bool> everResponded; 

    struct TargetInfo {
        int subAddr;
        int wordCount;
    };
    std::map<int, TargetInfo> knownTargets;
}

int main() {
    std::signal(SIGINT, handleShutdownSignal);
    std::signal(SIGTERM, handleShutdownSignal);

    std::cout << "[BC] Bus Controller Baslatildi (RT'ler kendini duyurdukca otomatik pollinge eklenir)" << std::endl;

    UdpBus bus("127.0.0.1", 8080);

    bus.setReceiveCallback([](const std::string& raw_data) {
        try {
            json parsed = json::parse(raw_data);
            if (parsed.contains("protocol") && parsed["protocol"] == "RT_ANNOUNCE") {
                int rtAddr = parsed.value("rt_address", -1);
                if (rtAddr < 0 || !parsed.contains("active_subaddresses")) return;

                std::vector<int> subs = parsed["active_subaddresses"].get<std::vector<int>>();
                if (subs.empty()) return;
                int subAddr = subs.front();
                int wordCount = parsed.value("word_count", 1);
                if (wordCount < 1) wordCount = 1;

                std::lock_guard<std::mutex> lock(responseMutex);
                auto it = knownTargets.find(rtAddr);
                // "kesfedildi" mesaji sadece GERCEK bir kesif olayinda
                // (yeni RT ya da subAddr degisimi) basiliyor. wordCount ise
                // artik her duyuruda rastgele degistigi icin (bkz. RT'nin
                // word_count_min/max ozelligi), bunu da kosula dahil etmek
                // her saniye anlamsiz bir "kesfedildi" spam'ine yol aciyordu.
                // wordCount yine de sessizce guncelleniyor, BC polling'de
                // hep en guncel degeri kullanmaya devam ediyor.
                bool isNewDiscovery = (it == knownTargets.end() || it->second.subAddr != subAddr);
                if (isNewDiscovery) {
                    std::cout << "[BC BILGI] RT_" << rtAddr << " kesfedildi (SubAddr " << subAddr << ")" << std::endl;
                }
                knownTargets[rtAddr] = {subAddr, wordCount};
                return;
            }
        } catch (...) {

        }

        auto msg = DataLinkLayer::decode(raw_data); 
        if (!msg.isValid) return;

        if (msg.type == WordType::STATUS) {
            std::cout << "[BC ALDI] RT_" << msg.rtAddress << " Status -> Durum: "
                      << (msg.busy ? "MESGUL" : "HAZIR");
            if (msg.error) {
                std::cout << " [HATA BITI SET]";
            }
            std::cout << std::endl;
        } else if (msg.type == WordType::DATA) {
            std::cout << "[BC ALDI] Gelen Veri Paket Degeri";
            if (msg.wordCount > 1) {
                std::cout << " (Word " << (msg.wordIndex + 1) << "/" << msg.wordCount << ")";
            }
            std::cout << ": 0x" << std::hex << msg.payload << std::dec;
            if (msg.parityError) {
                // Veri hala RT'nin canli oldugunu kanitladigi icin timeout
                // takibini etkilemiyoruz, ama BC'nin bu veriye guvenmemesi
                // gerektigini acikca gosteriyoruz.
                std::cout << " [!!! PARITY HATASI - VERIYE GUVENME !!!]";
            }
            std::cout << "\n" << std::endl;
        } else {
            return;
        }

        std::lock_guard<std::mutex> lock(responseMutex);
        lastResponseTime[msg.rtAddress] = std::chrono::steady_clock::now();
        everResponded[msg.rtAddress] = true;
    });

    bus.startListening();

    const int pollIntervalMs = 500;

    while (g_running) { 
        std::vector<std::pair<int, TargetInfo>> targets;
        {
            std::lock_guard<std::mutex> lock(responseMutex);
            targets.assign(knownTargets.begin(), knownTargets.end());
        }

        if (targets.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }

        for (const auto& [rtAddr, info] : targets) {
            if (!g_running) break;
            int subAddr = info.subAddr;

            auto sendTime = std::chrono::steady_clock::now();
            std::string packet = DataLinkLayer::encodeCommand(rtAddr, 1, subAddr, info.wordCount);
            bus.sendData(packet);

            std::this_thread::sleep_for(std::chrono::milliseconds(pollIntervalMs));

            bool responded = false;
            bool seenBefore = false;
            {
                std::lock_guard<std::mutex> lock(responseMutex);
                seenBefore = everResponded.count(rtAddr) > 0 && everResponded[rtAddr];
                auto it = lastResponseTime.find(rtAddr);
                if (it != lastResponseTime.end() && it->second > sendTime) {
                    responded = true;
                }
            }

            if (!responded && seenBefore) {
                std::cout << "[BC UYARI] RT_" << rtAddr << " (SubAddr " << subAddr
                          << ") zaman asimina ugradi / cevap yok!" << std::endl;
            }
        }
    }

    std::cout << "[BILGI] Kapatma sinyali alindi, BC durduruluyor..." << std::endl;
    bus.stop();
    return 0;
}
