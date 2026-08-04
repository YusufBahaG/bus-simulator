#include <SFML/Graphics.hpp>
#include <iostream>
#include <vector>
#include <string>
#include <mutex>
#include <map>
#include <chrono>
#include <fstream>
#include <ctime>
#include <nlohmann/json.hpp>
#include "UdpBus.h"
#include "Arinc429Layer.h"

using json = nlohmann::json;

struct RTState {
    bool hasError = false;
    bool isOnline = false;
    std::chrono::steady_clock::time_point lastSeen;
    std::chrono::steady_clock::time_point lastErrorTime;
};

struct A429State {
    bool isOnline = false;
    bool hasError = false;
    std::chrono::steady_clock::time_point lastSeen;
    std::chrono::steady_clock::time_point lastErrorTime;
};

struct LogEntry {
    std::string text;
    sf::Color color;
};

std::vector<LogEntry> logLines;
std::map<int, RTState> activeRTs;
std::map<int, A429State> activeA429; 
std::mutex dataMutex;

const int OFFLINE_TIMEOUT_SECONDS = 5;

// Bir hata gorulunce LED'i en az bu kadar saniye kirmizi tutuyoruz. Aksi
// halde hatali bir STATUS/SSM/parite paketinden hemen sonra gelen tamamen
// normal bir DATA paketi, hasError'u aninda false'a ceker ve LED kirmizidan
// yesile donerdi - kullanici hatayi gormeye firsat bulamadan kaybolurdu.
const int ERROR_LATCH_SECONDS = 3;

std::ofstream errorLogFile;


std::string currentTimestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf;
    localtime_s(&tmBuf, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmBuf);
    return std::string(buf);
}

void logErrorToFile(const std::string& message) {
    if (errorLogFile.is_open()) {
        errorLogFile << "[" << currentTimestamp() << "] " << message << std::endl;
    }
}

struct MonitorConfig {
    std::string busIp = "127.0.0.1";
    int busPort = 8080;
};

MonitorConfig loadConfiguration(const std::string& filename) {
    MonitorConfig config;
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cerr << "[UYARI] " << filename << " bulunamadi! Varsayilan (localhost) kullanilacak." << std::endl;
        return config;
    }

    try {
        json j;
        file >> j;
        if (j.contains("network_config")) {
            config.busIp = j["network_config"].value("bus_ip", "127.0.0.1");
            config.busPort = j["network_config"].value("bus_port", 8080);
        }
        std::cout << "[BILGI] Konfigurasyon basariyla yuklendi: " << filename << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "[HATA] JSON parse hatasi: " << e.what() << " | Varsayilanlar kullanilacak." << std::endl;
    }

    return config;
}

int main(int argc, char* argv[]) {
    std::string configFile = "monitor_config.json";
    if (argc > 1) {
        configFile = argv[1];
    }

    MonitorConfig config = loadConfiguration(configFile);
    std::string monitorIp = config.busIp;
    int monitorPort = config.busPort;
    std::cout << " Bus IP   : " << monitorIp << std::endl;
    std::cout << " Bus Port : " << monitorPort << std::endl;

    errorLogFile.open("bus_errors.log", std::ios::app);
    if (!errorLogFile.is_open()) {
        std::cerr << "[UYARI] bus_errors.log acilamadi, hata kayitlari sadece ekranda gosterilecek." << std::endl;
    } else {
        errorLogFile << "\n=== Monitor oturumu baslatildi: " << currentTimestamp() << " ===" << std::endl;
    }

    UdpBus monitorBus(monitorIp, monitorPort);

    monitorBus.setReceiveCallback([](const std::string& receivedData) {
        std::lock_guard<std::mutex> lock(dataMutex); 
        char formattedLine[256]; 

        try {
            json parsedData = json::parse(receivedData);
            

            if (parsedData.contains("protocol") && parsedData["protocol"] == "ARINC429") {
                auto word = Arinc429Layer::decode(receivedData);
                if (!word.isValid) return;

                int txId = word.txId;
                activeA429[txId].isOnline = true;
                activeA429[txId].lastSeen = std::chrono::steady_clock::now();

                bool ssmFault = (word.ssm != Arinc429Ssm::NORMAL_OPERATION);
                if (ssmFault || word.parityMismatch) {
                    activeA429[txId].hasError = true;
                    activeA429[txId].lastErrorTime = std::chrono::steady_clock::now();
                }

                if (word.parityMismatch) {
                    snprintf(formattedLine, sizeof(formattedLine),
                             "[ARINC 429] Tx_%-2d | Label: %03o | SDI: %d | Deger: %d [!!! PARITE HATASI !!!]",
                             txId, word.label, word.sdi, word.data);
                    logLines.push_back({std::string(formattedLine), sf::Color::Red});
                    logErrorToFile(formattedLine);
                } else if (ssmFault) {
                    snprintf(formattedLine, sizeof(formattedLine),
                             "[ARINC 429] Tx_%-2d | Label: %03o | SDI: %d | Deger: %d [SSM: %s]",
                             txId, word.label, word.sdi, word.data, Arinc429Layer::ssmToString(word.ssm).c_str());
                    logLines.push_back({std::string(formattedLine), sf::Color::Yellow});
                    logErrorToFile(formattedLine);
                } else {
                    snprintf(formattedLine, sizeof(formattedLine),
                             "[ARINC 429] Tx_%-2d | Label: %03o | SDI: %d | Deger: %d", txId, word.label, word.sdi, word.data);
                    logLines.push_back({std::string(formattedLine), sf::Color::Cyan});
                }
            }

            else {
                std::string packetType = parsedData.contains("type") ? parsedData["type"].get<std::string>() : "UNKNOWN";

                if (parsedData.contains("rtAddress")) {
                    int currentRt = parsedData["rtAddress"].get<int>();
                    if (packetType != "COMMAND") {
                        bool hasError = parsedData.contains("error") ? parsedData["error"].get<bool>() : false;
                        
                        if (parsedData.contains("parityError") && parsedData["parityError"].get<bool>()) {
                            hasError = true;
                        }

                        if (hasError) {
                            activeRTs[currentRt].hasError = true;
                            activeRTs[currentRt].lastErrorTime = std::chrono::steady_clock::now();
                        }
                        activeRTs[currentRt].isOnline = true;
                        activeRTs[currentRt].lastSeen = std::chrono::steady_clock::now();
                    } else if (activeRTs.find(currentRt) == activeRTs.end()) {
                        activeRTs[currentRt].isOnline = false;
                    }

                    if (packetType == "COMMAND") {
                        int subAddr = parsedData.contains("subAddress") ? parsedData["subAddress"].get<int>() : 0;
                        snprintf(formattedLine, sizeof(formattedLine), "[BC -> RT_%-2d] COMMAND | SubAddress: %02d", currentRt, subAddr);
                        logLines.push_back({std::string(formattedLine), sf::Color::Green});
                    } 
                    else if (packetType == "STATUS") {
                        bool isError = parsedData.contains("error") ? parsedData["error"].get<bool>() : false;
                        bool isBusy = parsedData.contains("busy") ? parsedData["busy"].get<bool>() : false;

                        // busy ve error birbirinden bagimsiz bayraklar; ikisi
                        // ayni anda set olabilir (BC'nin kendi konsolu zaten
                        // bu ikisini birlikte gosteriyordu, monitor daha once
                        // busy'yi hic okumuyordu).
                        snprintf(formattedLine, sizeof(formattedLine), "[RT_%-2d -> BC] STATUS  | State: %s%s",
                                 currentRt, isBusy ? "MESGUL" : "READY", isError ? " [!!! ERROR FLAG !!!]" : "");

                        sf::Color color = isError ? sf::Color::Red : (isBusy ? sf::Color::Yellow : sf::Color::Green);
                        logLines.push_back({std::string(formattedLine), color});
                        if (isError) {
                            logErrorToFile(formattedLine);
                        }
                    }
                    else if (packetType == "DATA") {
                        int rawWord = parsedData.contains("raw_word") ? parsedData["raw_word"].get<int>() : 0;
                        int wordIndex = parsedData.value("word_index", 0);
                        int wordCount = parsedData.value("word_count", 1);

                        bool hasParityError = parsedData.contains("parityError") ? parsedData["parityError"].get<bool>() : false;

                        char wordTag[16] = "";
                        if (wordCount > 1) {
                            snprintf(wordTag, sizeof(wordTag), "(W%d/%d) ", wordIndex + 1, wordCount);
                        }

                        if (hasParityError) {
                            snprintf(formattedLine, sizeof(formattedLine), "[RT_%-2d -> BC] DATA    | %sHex: 0x%04X [!!! PARITY HATASI !!!]", currentRt, wordTag, rawWord);
                            logLines.push_back({std::string(formattedLine), sf::Color::Red});
                            logErrorToFile(formattedLine);
                        } else {
                            snprintf(formattedLine, sizeof(formattedLine), "[RT_%-2d -> BC] DATA    | %sHex: 0x%04X", currentRt, wordTag, rawWord);
                            logLines.push_back({std::string(formattedLine), sf::Color::Green});
                        }
                    }
                }
            }
        } catch (const std::exception&) {
            snprintf(formattedLine, sizeof(formattedLine), "[BUS MONITOR] [!!! KRITIK HATA !!!] Bozuk JSON / Format Tespit Edildi! (Kaynak RT belirlenemedi)");
            logLines.push_back({std::string(formattedLine), sf::Color::Red});
            logErrorToFile(formattedLine);
        }

        if (logLines.size() > 35) logLines.erase(logLines.begin());
    });

    monitorBus.startListening();

    sf::RenderWindow window(sf::VideoMode(1280, 720), "Avionic Bus Monitor", sf::Style::Titlebar | sf::Style::Close);
    window.setFramerateLimit(60);
    sf::Color backgroundColor(20, 20, 25);

    sf::Font font;
    bool fontLoaded = font.loadFromFile("C:/Windows/Fonts/consola.ttf") ||
                       font.loadFromFile("C:/Windows/Fonts/arial.ttf");
    if (!fontLoaded) {
        std::cerr << "[HATA] Font yuklenemedi (consola.ttf / arial.ttf bulunamadi). "
                      "Monitor arayuzu metinsiz calisamayacagi icin sonlandiriliyor." << std::endl;
        return EXIT_FAILURE;
    }

    sf::Text titleText("MIL-STD-1553 & ARINC 429 BUS MONITOR", font, 24);
    titleText.setPosition(20.f, 20.f);
    titleText.setFillColor(sf::Color::White);

    while (window.isOpen()) {
        sf::Event event;
        while (window.pollEvent(event)) {
            if (event.type == sf::Event::Closed) window.close();
        }

        window.clear(backgroundColor);
        window.draw(titleText);

        auto currentTime = std::chrono::steady_clock::now();
        
        {
            std::lock_guard<std::mutex> lock(dataMutex);
            
            int index = 0;
            

            for (auto& [rtAddr, state] : activeRTs) {
                if (state.isOnline) {
                    auto timeDiff = std::chrono::duration_cast<std::chrono::seconds>(currentTime - state.lastSeen).count();
                    
                    if (timeDiff >= OFFLINE_TIMEOUT_SECONDS) {
                        state.isOnline = false;
                        char timeoutLine[128];
                        snprintf(timeoutLine, sizeof(timeoutLine), "[BUS MONITOR] [!!! ALARM !!!] RT_%d DUSTU / CEVAP YOK (TIMEOUT)!", rtAddr);
                        logLines.push_back({std::string(timeoutLine), sf::Color::Red});
                        logErrorToFile(timeoutLine);
                        if (logLines.size() > 35) logLines.erase(logLines.begin());
                    }
                }

                if (state.hasError) {
                    auto errorAge = std::chrono::duration_cast<std::chrono::seconds>(currentTime - state.lastErrorTime).count();
                    if (errorAge >= ERROR_LATCH_SECONDS) {
                        state.hasError = false;
                    }
                }

                sf::CircleShape led(12.f);
                led.setPosition(30.f, 100.f + (index * 40.f));

                if (!state.isOnline) {
                    led.setFillColor(sf::Color(80, 80, 80));
                } else if (state.hasError) {
                    led.setFillColor(sf::Color::Red);
                } else {
                    led.setFillColor(sf::Color::Green);
                }

                sf::Text label("RT_" + std::to_string(rtAddr) + " STATUS", font, 16);
                label.setPosition(65.f, 98.f + (index * 40.f));
                label.setFillColor(state.isOnline ? sf::Color::White : sf::Color(150, 150, 150));

                window.draw(led);
                window.draw(label);
                index++; 
            }

            for (auto& [txId, state] : activeA429) {
                if (state.isOnline) {
                    auto timeDiff = std::chrono::duration_cast<std::chrono::seconds>(currentTime - state.lastSeen).count();
                    
                    if (timeDiff >= OFFLINE_TIMEOUT_SECONDS) {
                        state.isOnline = false;
                        char timeoutLine[128];
                        snprintf(timeoutLine, sizeof(timeoutLine), "[BUS MONITOR] [!!! ALARM !!!] A429 Tx_%d DUSTU / YAYIN YOK!", txId);
                        logLines.push_back({std::string(timeoutLine), sf::Color::Red});
                        logErrorToFile(timeoutLine);
                        if (logLines.size() > 35) logLines.erase(logLines.begin());
                    }
                }

                if (state.hasError) {
                    auto errorAge = std::chrono::duration_cast<std::chrono::seconds>(currentTime - state.lastErrorTime).count();
                    if (errorAge >= ERROR_LATCH_SECONDS) {
                        state.hasError = false;
                    }
                }

                sf::CircleShape led(12.f);
                led.setPosition(30.f, 100.f + (index * 40.f));

                if (!state.isOnline) {
                    led.setFillColor(sf::Color(80, 80, 80));
                } else if (state.hasError) {
                    led.setFillColor(sf::Color::Red);
                } else {
                    led.setFillColor(sf::Color::Cyan);
                }

                sf::Text label("Tx_" + std::to_string(txId) + " (A429)", font, 16);
                label.setPosition(65.f, 98.f + (index * 40.f));
                label.setFillColor(state.isOnline ? sf::Color::White : sf::Color(150, 150, 150));

                window.draw(led);
                window.draw(label);
                index++; 
            }
            float currentY = 80.f;
            for (const auto& logEntry : logLines) {
                sf::Text lineText(logEntry.text, font, 14);
                lineText.setPosition(320.f, currentY);
                lineText.setFillColor(logEntry.color); 
                window.draw(lineText);
                currentY += 16.f; 
            }
        }
        
        window.display();
    }

    monitorBus.stop();
    return 0;
}