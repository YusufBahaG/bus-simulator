#pragma once
#include <string>
#include <cstdint>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

// ARINC 429 Sign/Status Matrix (BNR veri icin yaygin kullanilan 2-bit kodlama).
enum class Arinc429Ssm {
    FAILURE_WARNING = 0,   // 00
    NO_COMPUTED_DATA = 1,  // 01
    FUNCTIONAL_TEST = 2,   // 10
    NORMAL_OPERATION = 3   // 11
};

class Arinc429Layer {
public:
    static std::string ssmToString(Arinc429Ssm ssm) {
        switch (ssm) {
            case Arinc429Ssm::FAILURE_WARNING:  return "FAILURE_WARNING";
            case Arinc429Ssm::NO_COMPUTED_DATA: return "NO_COMPUTED_DATA";
            case Arinc429Ssm::FUNCTIONAL_TEST:  return "FUNCTIONAL_TEST";
            default:                             return "NORMAL_OPERATION";
        }
    }

    static Arinc429Ssm ssmFromValue(uint8_t v) {
        switch (v & 0x3u) {
            case 0:  return Arinc429Ssm::FAILURE_WARNING;
            case 1:  return Arinc429Ssm::NO_COMPUTED_DATA;
            case 2:  return Arinc429Ssm::FUNCTIONAL_TEST;
            default: return Arinc429Ssm::NORMAL_OPERATION;
        }
    }


    static uint8_t reverseBits8(uint8_t v) {
        uint8_t r = 0;
        for (int i = 0; i < 8; ++i) {
            if (v & (1u << i)) r |= static_cast<uint8_t>(1u << (7 - i));
        }
        return r;
    }


    //   bit 0-7   : Label      (8 bit)
    //   bit 8-9   : SDI        (2 bit)
    //   bit 10-28 : Data       (19 bit, two's complement signed integer)
    //   bit 29-30 : SSM        (2 bit)
    //   bit 31    : Parity     (odd parity)
    static uint32_t encodeRaw(uint8_t label, uint8_t sdi, int32_t data, Arinc429Ssm ssm, bool corruptParity) {
        uint32_t rawWord = 0;
        rawWord |= static_cast<uint32_t>(reverseBits8(label));
        rawWord |= (static_cast<uint32_t>(sdi) & 0x3u) << 8;
        rawWord |= (static_cast<uint32_t>(data) & 0x7FFFFu) << 10;
        rawWord |= (static_cast<uint32_t>(ssm) & 0x3u) << 29;

        int onesCount = 0;
        for (int i = 0; i < 31; ++i) {
            if (rawWord & (1u << i)) onesCount++;
        }
        bool parityBit = (onesCount % 2 == 0); // count of 1's should be odd; if even, parity bit must be set to 1
        if (corruptParity) parityBit = !parityBit; 
        if (parityBit) rawWord |= (1u << 31);

        return rawWord;
    }
    static std::string encode(int txId, uint8_t label, uint8_t sdi, int32_t data, 
                               Arinc429Ssm ssm, bool corruptParity) {
        uint32_t rawWord = encodeRaw(label, sdi, data, ssm, corruptParity);

        json j;
        j["protocol"] = "ARINC429";
        j["txId"] = txId;
        j["raw_word"] = rawWord;
        return j.dump();
    }

    struct DecodedWord {
        int txId = 0;
        uint32_t rawWord = 0;
        uint8_t label = 0;
        uint8_t sdi = 0;
        int32_t data = 0;
        Arinc429Ssm ssm = Arinc429Ssm::NORMAL_OPERATION;
        bool parityMismatch = false; // line error or parity bit mismatch
        bool isValid = false;
    };
    static DecodedWord decode(const std::string& rawPacket) {
        DecodedWord result;
        try {
            json j = json::parse(rawPacket);
            if (!j.contains("protocol") || j["protocol"] != "ARINC429") {
                return result;
            }
            if (!j.contains("raw_word")) {
                // Eksik raw_word'u sessizce 0 kabul edip devam etmek yerine
                // (ki bu, hicbir sey yokken sanki gecerli-ama-bos bir word
                // gelmis gibi davranirdi), paketi acikca gecersiz sayiyoruz.
                return result;
            }

            result.txId = j.value("txId", 0);
            result.rawWord = j.at("raw_word").get<uint32_t>();

            uint8_t wireLabelByte = static_cast<uint8_t>(result.rawWord & 0xFFu);
            result.label = reverseBits8(wireLabelByte);

            result.sdi = static_cast<uint8_t>((result.rawWord >> 8) & 0x3u);

            uint32_t rawData19 = (result.rawWord >> 10) & 0x7FFFFu;
            if (rawData19 & 0x40000u) { 
                result.data = static_cast<int32_t>(rawData19 | 0xFFF80000u); 
            } else {
                result.data = static_cast<int32_t>(rawData19);
            }

            result.ssm = ssmFromValue(static_cast<uint8_t>((result.rawWord >> 29) & 0x3u));

            int onesCount = 0;
            for (int i = 0; i < 32; ++i) {
                if (result.rawWord & (1u << i)) onesCount++;
            }
            result.parityMismatch = (onesCount % 2 == 0); //must be odd parity; if even, parity mismatch

            result.isValid = true;
        } catch (...) {
            result.isValid = false;
        }
        return result;
    }
};
