#pragma once

/**
 * @file LoraWebUI.h
 * @brief DomoticsCore WebUI provider for LoraComponent.
 */

#include "LoraComponent.h"

#include <DomoticsCore/BaseWebUIComponents.h>
#include <DomoticsCore/IWebUIProvider.h>
#include <DomoticsCore/WebUI.h>
#include <ArduinoJson.h>

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <map>

namespace DomoticsCore {
namespace Components {
namespace WebUI {

/**
 * @brief Web interface for SX1262 status and all SX1262::begin() arguments.
 */
class LoraWebUI : public CachingWebUIProvider {
public:
    explicit LoraWebUI(LoraComponent* component) : lora_(component) {}

    /** @brief Set an optional persistence callback for accepted settings. */
    void setConfigSaveCallback(LoraComponent::ConfigSaveCallback callback) {
        if (lora_) lora_->setConfigSaveCallback(callback);
    }

    String getWebUIName() const override {
        return lora_ ? lora_->metadata.name : String("LoRa");
    }

    String getWebUIVersion() const override {
        return lora_ ? lora_->metadata.version : String("1.0.0");
    }

protected:
    void buildContexts(std::vector<WebUIContext>& contexts) override {
        if (!lora_) return;

        contexts.push_back(
            WebUIContext::statusBadge("lora_status", "LoRa", "dc-radio")
                .withField(WebUIField("state", "State", WebUIFieldType::Status, "OFF"))
                .withRealTime(2000)
                .withAPI("/api/lora/status"));

        WebUIField bandwidth("bandwidth", "Bandwidth", WebUIFieldType::Select, "125");
        bandwidth.addOption("7.8", "7.8 kHz")
                 .addOption("10.4", "10.4 kHz")
                 .addOption("15.6", "15.6 kHz")
                 .addOption("20.8", "20.8 kHz")
                 .addOption("31.25", "31.25 kHz")
                 .addOption("41.7", "41.7 kHz")
                 .addOption("62.5", "62.5 kHz")
                 .addOption("125", "125 kHz")
                 .addOption("250", "250 kHz")
                 .addOption("500", "500 kHz");

        WebUIField spreadingFactor("spreading_factor", "Spreading Factor",
                                   WebUIFieldType::Select, "9");
        for (uint8_t value = 5; value <= 12; ++value) {
            spreadingFactor.addOption(String(value), "SF" + String(value));
        }

        WebUIField codingRate("coding_rate", "Coding Rate", WebUIFieldType::Select, "7");
        for (uint8_t value = 4; value <= 8; ++value) {
            codingRate.addOption(String(value), "4/" + String(value));
        }

        WebUIField tcxoVoltage("tcxo_voltage", "TCXO Voltage",
                               WebUIFieldType::Select, "1.8");
        tcxoVoltage.addOption("0", "0 V (XTAL)")
                   .addOption("1.6", "1.6 V")
                   .addOption("1.7", "1.7 V")
                   .addOption("1.8", "1.8 V")
                   .addOption("2.2", "2.2 V")
                   .addOption("2.4", "2.4 V")
                   .addOption("2.7", "2.7 V")
                   .addOption("3.0", "3.0 V")
                   .addOption("3.3", "3.3 V");

        WebUIContext settings =
            WebUIContext::settings("lora_settings", "SX1262 Configuration");
        settings.withField(WebUIField("frequency", "Frequency", WebUIFieldType::Float,
                                     "915", "MHz").range(150, 960))
                .withField(bandwidth)
                .withField(spreadingFactor)
                .withField(codingRate)
                .withField(WebUIField("sync_word", "Sync Word (decimal)",
                                     WebUIFieldType::Number, "18").range(0, 255))
                .withField(WebUIField("output_power", "Output Power",
                                     WebUIFieldType::Number, "10", "dBm").range(-9, 22))
                .withField(WebUIField("preamble_length", "Preamble Length",
                                     WebUIFieldType::Number, "8", "symbols").range(0, 65535))
                .withField(tcxoVoltage)
                .withField(WebUIField("use_regulator_ldo", "Use LDO Regulator",
                                     WebUIFieldType::Boolean, "false"))
                .withAPI("/api/lora/settings");
        contexts.push_back(settings);

        contexts.push_back(
            WebUIContext("lora_detail", "SX1262 Radio", "dc-radio",
                         WebUILocation::ComponentDetail, WebUIPresentation::Card)
                .withField(WebUIField("state", "State", WebUIFieldType::Display,
                                     "Not initialized", "", true))
                .withField(WebUIField("frequency", "Frequency", WebUIFieldType::Display,
                                     "", "MHz", true))
                .withField(WebUIField("modulation", "Modulation", WebUIFieldType::Display,
                                     "", "", true))
                .withField(WebUIField("power", "Output Power", WebUIFieldType::Display,
                                     "", "dBm", true))
                .withField(WebUIField("last_error", "RadioLib Result",
                                     WebUIFieldType::Display, "0", "", true))
                .withRealTime(2000)
                .withAPI("/api/lora/detail"));
    }

public:
    String getWebUIData(const String& contextId) override {
        if (!lora_) return "{}";

        JsonDocument doc;
        const LoraConfig& config = lora_->getConfig();

        if (contextId == "lora_status") {
            doc["state"] = lora_->isReady() ? "true" : "false";
            doc["state_label"] = lora_->isReady() ? "Ready" : "Error";
            doc["ready"] = lora_->isReady();
        } else if (contextId == "lora_settings") {
            writeConfig(doc, config);
        } else if (contextId == "lora_detail") {
            doc["state"] = lora_->isReady() ? "Ready" : "Not initialized";
            doc["frequency"] = config.frequency;
            doc["modulation"] = "BW " + String(config.bandwidth) + " kHz, SF" +
                                String(config.spreadingFactor) + ", CR 4/" +
                                String(config.codingRate);
            doc["power"] = config.outputPower;
            doc["last_error"] = lora_->getLastRadioError();
        }

        String json;
        return serializeJson(doc, json) == 0 ? String("{}") : json;
    }

    bool hasDataChanged(const String& contextId) override {
        if (!lora_) return false;
        if (contextId == "lora_status") {
            return readyState_.hasChanged(lora_->isReady());
        }
        return true;
    }

    String handleWebUIRequest(const String& contextId, const String& /*endpoint*/,
                              const String& method,
                              const std::map<String, String>& params) override {
        if (!lora_) return errorResponse("Component not available");
        if (method == "GET") return "{\"success\":true}";
        if (method != "POST") return errorResponse("Method not allowed");
        if (contextId != "lora_settings") return errorResponse("Unknown request");

        const auto fieldIt = params.find("field");
        const auto valueIt = params.find("value");
        if (fieldIt == params.end() || valueIt == params.end()) {
            return errorResponse("Missing field or value");
        }

        LoraConfig config = lora_->getConfig();
        String parseError;
        if (!updateField(config, fieldIt->second, valueIt->second, parseError)) {
            return errorResponse(parseError);
        }

        String validationError;
        if (!LoraComponent::validateConfig(config, validationError)) {
            return errorResponse(validationError);
        }
        if (!lora_->setConfig(config)) {
            return errorResponse("RadioLib rejected configuration (error " +
                                 String(lora_->getLastRadioError()) + ")");
        }
        return "{\"success\":true}";
    }

private:
    static void writeConfig(JsonDocument& doc, const LoraConfig& config) {
        doc["frequency"] = config.frequency;
        doc["bandwidth"] = config.bandwidth;
        doc["spreading_factor"] = config.spreadingFactor;
        doc["coding_rate"] = config.codingRate;
        doc["sync_word"] = config.syncWord;
        doc["output_power"] = config.outputPower;
        doc["preamble_length"] = config.preambleLength;
        doc["tcxo_voltage"] = config.tcxoVoltage;
        doc["use_regulator_ldo"] = config.useRegulatorLDO;
    }

    static bool updateField(LoraConfig& config, const String& field,
                            const String& value, String& error) {
        if (field == "frequency") {
            return parseFloat(value, config.frequency, error);
        }
        if (field == "bandwidth") {
            return parseFloat(value, config.bandwidth, error);
        }
        if (field == "spreading_factor") {
            return parseInteger(value, config.spreadingFactor, error);
        }
        if (field == "coding_rate") {
            return parseInteger(value, config.codingRate, error);
        }
        if (field == "sync_word") {
            return parseInteger(value, config.syncWord, error);
        }
        if (field == "output_power") {
            return parseInteger(value, config.outputPower, error);
        }
        if (field == "preamble_length") {
            return parseInteger(value, config.preambleLength, error);
        }
        if (field == "tcxo_voltage") {
            return parseFloat(value, config.tcxoVoltage, error);
        }
        if (field == "use_regulator_ldo") {
            if (value == "true" || value == "1") {
                config.useRegulatorLDO = true;
                return true;
            }
            if (value == "false" || value == "0") {
                config.useRegulatorLDO = false;
                return true;
            }
            error = "invalid boolean value";
            return false;
        }
        error = "unknown field";
        return false;
    }

    static bool parseFloat(const String& text, float& output, String& error) {
        if (text.isEmpty()) {
            error = "value is required";
            return false;
        }
        char* end = nullptr;
        errno = 0;
        const float value = std::strtof(text.c_str(), &end);
        if (errno == ERANGE || end == text.c_str() || *end != '\0' ||
            !std::isfinite(value)) {
            error = "invalid numeric value";
            return false;
        }
        output = value;
        return true;
    }

    template <typename Integer>
    static bool parseInteger(const String& text, Integer& output, String& error) {
        if (text.isEmpty()) {
            error = "value is required";
            return false;
        }
        char* end = nullptr;
        errno = 0;
        const long value = std::strtol(text.c_str(), &end, 10);
        if (errno == ERANGE || end == text.c_str() || *end != '\0' ||
            value < static_cast<long>(std::numeric_limits<Integer>::min()) ||
            value > static_cast<long>(std::numeric_limits<Integer>::max())) {
            error = "integer value is out of range";
            return false;
        }
        output = static_cast<Integer>(value);
        return true;
    }

    static String errorResponse(const String& message) {
        JsonDocument doc;
        doc["success"] = false;
        doc["error"] = message;
        String json;
        return serializeJson(doc, json) == 0
            ? String("{\"success\":false}")
            : json;
    }

    LoraComponent* lora_; // Non-owning pointer
    LazyState<bool> readyState_;
};

} // namespace WebUI
} // namespace Components
} // namespace DomoticsCore
