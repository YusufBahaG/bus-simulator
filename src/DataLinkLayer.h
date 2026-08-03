#pragma once
#include <string>
#include <cstdint>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

enum class WordType {
    COMMAND,
    DATA,
    STATUS
};

class DataLinkLayer {
public:
    static std::string encodeCommand(uint16_t rtAddr, uint16_t tr, uint16_t subAddr, uint16_t wc) {
        // Gercek 1553'te word count 5 bit'tir (0-31); alan degeri 0, donanim
        // konvansiyonuyla "32 kelime" anlamina gelir (0 kelime anlamsiz
        // oldugu icin). Yani wc=32 icin rawWordCountField bilerek 0 gosterir
        // - bu bir kesim/truncation hatasi degil, gercek donanim davranisidir.
        // Asil (1-32 araligindaki) deger, DATA word'lerine eklenen rtAddress
        // gibi, ayri bir JSON alaninda ("wordCount") pratik kullanim icin
        // ayrica tasiniyor; decode() bu alani okur, raw_word'den cikarmaz.
        uint16_t rawWordCountField = wc & 0x1F;
        uint16_t rawWord = (rtAddr & 0x1F) << 11 | (tr & 0x1) << 10 | (subAddr & 0x1F) << 5 | rawWordCountField;

        json j;
        j["layer"] = "DataLink";
        j["type"] = "COMMAND";
        j["raw_word"] = rawWord;
        j["rtAddress"] = rtAddr;
        j["trBit"] = tr;
        j["subAddress"] = subAddr;
        j["wordCount"] = wc;
        return j.dump();
    }

    static std::string encodeData(uint16_t rtAddr, uint16_t dataValue, uint16_t wordIndex = 0, uint16_t wordCount = 1) {
        json j;
        j["layer"] = "DataLink";
        j["type"] = "DATA";
        j["raw_word"] = dataValue;
        j["rtAddress"] = rtAddr;
        j["payload"] = dataValue;
        j["word_index"] = wordIndex;
        j["word_count"] = wordCount;
        return j.dump();
    }


    static std::string encodeStatus(uint16_t rtAddr, bool busy, bool error) {
        uint16_t rawWord = (rtAddr & 0x1F) << 11 | (busy ? 1 : 0) << 3 | (error ? 1 : 0) << 0;

        json j;
        j["layer"] = "DataLink";
        j["type"] = "STATUS";
        j["raw_word"] = rawWord;
        j["rtAddress"] = rtAddr;
        j["busy"] = busy;
        j["error"] = error;
        return j.dump();
    }


    struct DecodedMessage {
        WordType type;
        uint16_t rtAddress = 0;
        uint16_t trBit = 0;
        uint16_t subAddress = 0;
        uint16_t wordCount = 0;
        uint16_t wordIndex = 0;
        uint16_t payload = 0;
        bool busy = false;
        bool error = false;
        bool parityError = false; // sadece DATA icin anlamli
        bool isValid = false;
    };


    static DecodedMessage decode(const std::string& rawPacket) {
        DecodedMessage msg;
        try {
            json j = json::parse(rawPacket);
            std::string t = j["type"];

            if (t == "COMMAND") {
                msg.type = WordType::COMMAND;
                msg.rtAddress = j["rtAddress"];
                msg.trBit = j["trBit"];
                msg.subAddress = j["subAddress"];
                msg.wordCount = j["wordCount"];
                msg.isValid = true;
            } else if (t == "DATA") {
                msg.type = WordType::DATA;
                msg.rtAddress = j["rtAddress"];
                msg.payload = j["payload"];
                msg.wordIndex = j.value("word_index", static_cast<uint16_t>(0));
                msg.wordCount = j.value("word_count", static_cast<uint16_t>(1));
                msg.parityError = j.value("parityError", false);
                msg.isValid = true;
            } else if (t == "STATUS") {
                msg.type = WordType::STATUS;
                msg.rtAddress = j["rtAddress"];
                msg.busy = j["busy"];
                msg.error = j["error"];
                msg.isValid = true;
            }
        } catch (...) {
            msg.isValid = false;
        }
        return msg;
    }
};