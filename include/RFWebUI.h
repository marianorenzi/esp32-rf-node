#pragma once

/**
 * @file RFWebUI.h
 * @brief DomoticsCore WebUI provider for RFComponent.
 */

#include "RFComponent.h"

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

class RFWebUI : public CachingWebUIProvider {
public:
    explicit RFWebUI(RFComponent* component) : rf_(component) {}

    void setConfigSaveCallback(RFComponent::ConfigSaveCallback callback) {
        if (rf_) rf_->setConfigSaveCallback(callback);
    }

    String getWebUIName() const override {
        return rf_ ? rf_->metadata.name : String("RF");
    }

    String getWebUIVersion() const override {
        return rf_ ? rf_->metadata.version : String("1.0.0");
    }

protected:
    void buildContexts(std::vector<WebUIContext>& contexts) override {
        if (!rf_) return;

        contexts.push_back(
            WebUIContext::statusBadge("rf_status", "RF", "dc-radio")
                .withField(WebUIField("state", "State", WebUIFieldType::Status, "OFF"))
                .withRealTime(2000)
                .withAPI("/api/rf/status"));

        contexts.push_back(
            WebUIContext("rf_detail", "CC1101 Radio", "dc-radio",
                         WebUILocation::ComponentDetail, WebUIPresentation::Card)
                .withField(WebUIField("state", "State", WebUIFieldType::Display,
                                     "Not initialized", "", true))
                .withField(WebUIField("modulation", "Modulation", WebUIFieldType::Display,
                                     "", "", true))
                .withField(WebUIField("frequency", "Frequency", WebUIFieldType::Display,
                                     "", " MHz", true))
                .withField(WebUIField("receive_mode", "Receiver", WebUIFieldType::Display,
                                     "", "", true))
                .withField(WebUIField("rssi", "RSSI", WebUIFieldType::Display,
                                     "--", " dBm", true))
                .withField(WebUIField("lqi", "LQI", WebUIFieldType::Display,
                                     "--", "", true))
                .withField(WebUIField("last_error", "RadioLib Result", WebUIFieldType::Display,
                                     "0", "", true))
                .withField(WebUIField("raw_frames", "RAW Frames", WebUIFieldType::Display,
                                     "0", "", true))
                .withField(WebUIField("raw_dropped", "RAW Overruns", WebUIFieldType::Display,
                                     "0", "", true))
                .withRealTime(2000)
                .withAPI("/api/rf/detail"));

        WebUIField modulation("modulation", "Modulation", WebUIFieldType::Select, "ask");
        modulation.addOption("ask", "ASK / OOK")
                  .addOption("fsk", "2-FSK");

        WebUIField bandwidth("rx_bw", "Receiver Bandwidth",
                             WebUIFieldType::Select, "270");
        static constexpr const char* bandwidths[] = {
            "58", "68", "81", "102", "116", "135", "162", "203",
            "232", "270", "325", "406", "464", "541", "650", "812"
        };
        for (const char* value : bandwidths) {
            bandwidth.addOption(value, String(value) + " kHz");
        }

        WebUIField power("power", "Output Power", WebUIFieldType::Select, "10");
        static constexpr const char* powers[] = {
            "-30", "-20", "-15", "-10", "0", "5", "7", "10"
        };
        for (const char* value : powers) {
            power.addOption(value, String(value) + " dBm");
        }

        WebUIField shaping("shaping", "Data Shaping", WebUIFieldType::Select, "none");
        shaping.addOption("none", "None")
               .addOption("gaussian_0_5", "Gaussian BT=0.5 (GFSK)");

        WebUIField receiveMode("rx_mode", "Receiver Mode",
                               WebUIFieldType::Select, "async_direct");
        receiveMode.addOption("idle", "Idle")
                   .addOption("packet", "Packet RX")
                   .addOption("async_direct", "Async Direct RX");

        WebUIContext modem = WebUIContext::settings("rf_basic", "CC1101 Basic Configuration");
        modem.withField(WebUIField("enabled", "RF Enabled", WebUIFieldType::Boolean, "true"))
             .withField(modulation)
             .withField(WebUIField("freq", "Frequency", WebUIFieldType::Float,
                                  "433.92", " MHz"))
             .withField(WebUIField("rate", "Bit Rate", WebUIFieldType::Float,
                                  "4.8", " kbps").range(0.025f, 600.0f))
             .withField(WebUIField("freq_dev", "Frequency Deviation",
                                  WebUIFieldType::Float, "5", " kHz").range(1.587f, 380.8f))
             .withField(bandwidth)
             .withField(power)
             .withField(shaping)
             .withField(receiveMode)
             .withAPI("/api/rf/basic");
        contexts.push_back(modem);

        WebUIField preamble("preamble", "Preamble Length",
                            WebUIFieldType::Select, "16");
        static constexpr const char* preambles[] = {
            "16", "24", "32", "48", "64", "96", "128", "192"
        };
        for (const char* value : preambles) {
            preamble.addOption(value, String(value) + " bits");
        }

        WebUIField encoding("encoding", "Encoding", WebUIFieldType::Select, "nrz");
        encoding.addOption("nrz", "NRZ")
                .addOption("manchester", "Manchester")
                .addOption("whitening", "Data Whitening");

        WebUIField tolerance("rate_tol", "Bit Rate Tolerance",
                             WebUIFieldType::Select, "0");
        tolerance.addOption("0", "0%")
                 .addOption("1", "3.125%")
                 .addOption("2", "6.25%")
                 .addOption("3", "12.5%");

        WebUIField syncErrors("sync_errors", "Allowed Sync Errors",
                              WebUIFieldType::Select, "0");
        syncErrors.addOption("0", "0 bits")
                  .addOption("1", "1 bit");

        WebUIContext packet = WebUIContext::settings("rf_packet", "CC1101 Packet Mode");
        packet.withField(preamble)
              .withField(encoding)
              .withField(tolerance)
              .withField(WebUIField("sync_enabled", "Sync Word Enabled",
                                   WebUIFieldType::Boolean, "true"))
              .withField(WebUIField("sync_msb", "Sync Word MSB (decimal)",
                                   WebUIFieldType::Number, "18").range(1, 255))
              .withField(WebUIField("sync_lsb", "Sync Word LSB (decimal)",
                                   WebUIFieldType::Number, "173").range(1, 255))
              .withField(syncErrors)
              .withField(WebUIField("carrier_req", "Require Carrier Sense",
                                   WebUIFieldType::Boolean, "false"))
              .withField(WebUIField("crc_filter", "CRC Filtering",
                                   WebUIFieldType::Boolean, "true"))
              .withAPI("/api/rf/packet");
        contexts.push_back(packet);

        // WebUIField relativeThreshold("cs_relative", "Relative Carrier Threshold",
        //                              WebUIFieldType::Select, "0");
        // relativeThreshold.addOption("0", "Disabled")
        //                  .addOption("6", "6 dB RSSI rise")
        //                  .addOption("10", "10 dB RSSI rise")
        //                  .addOption("14", "14 dB RSSI rise");

        WebUIContext raw = WebUIContext::settings("rf_async", "CC1101 Async Direct Mode");
        raw
        //    .withField(WebUIField("cs_absolute", "Absolute Carrier Offset (-8 disables)",
        //                          WebUIFieldType::Number, "0", " dB").range(-8, 7))
        //    .withField(relativeThreshold)
           .withField(WebUIField("logging", "Log RAW Frames",
                                 WebUIFieldType::Boolean, "true"))
           .withField(WebUIField("min_pulse_us", "Minimum Pulse",
                                 WebUIFieldType::Number, "80", " us").range(10, 5000))
           .withField(WebUIField("duration_tol", "Pulse Duration Tolerance",
                                 WebUIFieldType::Number, "0.05").range(0.0f, 1.0f))
           .withField(WebUIField("frame_gap_us", "Frame Gap",
                                 WebUIFieldType::Number, "10000", " us").range(500, 1000000))
           .withField(WebUIField("min_frame_pulses", "Minimum Frame Pulses",
                                 WebUIFieldType::Number, "4").range(2, 256))
           .withField(WebUIField("emit_throttle_ms", "Repeat Emit Timeout",
                                 WebUIFieldType::Number, "500", " ms").range(0, 65535))
           .withAPI("/api/rf/async");
        contexts.push_back(raw);
    }

public:
    String getWebUIData(const String& contextId) override {
        if (!rf_) return "{}";

        JsonDocument doc;
        const RFConfig config = rf_->getConfig();

        if (contextId == "rf_status") {
            doc["state"] = rf_->isReady() ? "true" : "false";
            doc["state_label"] = rf_->getStateString();
            doc["ready"] = rf_->isReady();
        } else if (contextId == "rf_detail") {
            doc["state"] = rf_->getStateString();
            doc["modulation"] = RFComponent::modulationToString(config.modulation);
            doc["frequency"] = config.frequency;
            doc["receive_mode"] = RFComponent::receiveModeToString(config.receiveMode);
            if (rf_->isReady()) {
                doc["rssi"] = rf_->getRSSI();
                doc["lqi"] = rf_->getLQI();
            } else {
                doc["rssi"] = "--";
                doc["lqi"] = "--";
            }
            doc["last_error"] = rf_->getLastRadioError();
            doc["raw_frames"] = rf_->getRawFrameCount();
            doc["raw_dropped"] = rf_->getDroppedRawPulseCount();
        } else if (contextId == "rf_basic") {
            writeModemConfig(doc, config);
        } else if (contextId == "rf_packet") {
            writePacketConfig(doc, config);
        } else if (contextId == "rf_async") {
            writeRawConfig(doc, config);
        }

        String json;
        return serializeJson(doc, json) == 0 ? String("{}") : json;
    }

    bool hasDataChanged(const String& contextId) override {
        if (!rf_) return false;

        if (contextId == "rf_status") {
            return statusState_.hasChanged(rf_->getStateString());
        }
        if (contextId == "rf_basic") {
            return modemConfigState_.hasChanged(rf_->getConfig());
        }
        if (contextId == "rf_packet") {
            return packetConfigState_.hasChanged(rf_->getConfig());
        }
        if (contextId == "rf_async") {
            return rawConfigState_.hasChanged(rf_->getConfig());
        }
        if (contextId == "rf_detail") {
            DetailState current;
            current.state = rf_->getStateString();
            current.config = rf_->getConfig();
            current.lastError = rf_->getLastRadioError();
            current.rssi = rf_->isReady() ? static_cast<int16_t>(rf_->getRSSI()) : 0;
            current.lqi = rf_->isReady() ? rf_->getLQI() : 0;
            current.rawFrames = rf_->getRawFrameCount();
            current.rawDropped = rf_->getDroppedRawPulseCount();
            return detailState_.hasChanged(current);
        }
        return false;
    }

    String handleWebUIRequest(const String& contextId, const String& /*endpoint*/,
                              const String& method,
                              const std::map<String, String>& params) override {
        if (!rf_) return errorResponse("Component not available");
        if (method == "GET") return "{\"success\":true}";
        if (method != "POST") return errorResponse("Method not allowed");
        if (contextId != "rf_basic" &&
            contextId != "rf_packet" &&
            contextId != "rf_async") {
            return errorResponse("Unknown request");
        }

        const auto fieldIt = params.find("field");
        const auto valueIt = params.find("value");
        if (fieldIt == params.end() || valueIt == params.end()) {
            return errorResponse("Missing field or value");
        }

        RFConfig config = rf_->getConfig();
        String parseError;
        if (!updateField(config, fieldIt->second, valueIt->second, parseError)) {
            return errorResponse(parseError);
        }

        String validationError;
        if (!RFComponent::validateConfig(config, validationError)) {
            return errorResponse(validationError);
        }
        if (!rf_->setConfig(config)) {
            return errorResponse("RadioLib rejected configuration (error " +
                                 String(rf_->getLastRadioError()) + ")");
        }
        return "{\"success\":true}";
    }

private:
    struct DetailState {
        String state;
        RFConfig config;
        int16_t lastError = RADIOLIB_ERR_NONE;
        int16_t rssi = 0;
        uint8_t lqi = 0;
        uint32_t rawFrames = 0;
        uint32_t rawDropped = 0;

        bool operator==(const DetailState& other) const {
            return state == other.state && config == other.config &&
                   lastError == other.lastError && rssi == other.rssi && lqi == other.lqi &&
                   rawFrames == other.rawFrames && rawDropped == other.rawDropped;
        }
        bool operator!=(const DetailState& other) const { return !(*this == other); }
    };

    static const char* modulationValue(RFModulation modulation) {
        return modulation == RFModulation::ASK_OOK ? "ask" : "fsk";
    }

    static const char* shapingValue(RFDataShaping shaping) {
        return shaping == RFDataShaping::Gaussian05 ? "gaussian_0_5" : "none";
    }

    static const char* encodingValue(RFEncoding encoding) {
        switch (encoding) {
            case RFEncoding::Manchester: return "manchester";
            case RFEncoding::Whitening: return "whitening";
            default: return "nrz";
        }
    }

    static const char* receiveModeValue(RFReceiveMode mode) {
        switch (mode) {
            case RFReceiveMode::Packet: return "packet";
            case RFReceiveMode::AsyncDirect: return "async_direct";
            default: return "idle";
        }
    }

    static void writeModemConfig(JsonDocument& doc, const RFConfig& config) {
        doc["enabled"] = config.enabled;
        doc["modulation"] = modulationValue(config.modulation);
        doc["freq"] = config.frequency;
        doc["rate"] = config.bitRate;
        doc["freq_dev"] = config.frequencyDeviation;
        doc["rx_bw"] = config.receiverBandwidth;
        doc["power"] = config.outputPower;
        doc["shaping"] = shapingValue(config.dataShaping);
        doc["rx_mode"] = receiveModeValue(config.receiveMode);
    }

    static void writePacketConfig(JsonDocument& doc, const RFConfig& config) {
        doc["preamble"] = config.preambleLength;
        doc["encoding"] = encodingValue(config.encoding);
        doc["rate_tol"] = config.bitRateTolerance;
        doc["sync_enabled"] = config.syncWordEnabled;
        doc["sync_msb"] = config.syncWordHigh;
        doc["sync_lsb"] = config.syncWordLow;
        doc["sync_errors"] = config.maxSyncErrors;
        doc["carrier_req"] = config.requireCarrierSense;
        doc["crc_filter"] = config.crcFiltering;
    }

    static void writeRawConfig(JsonDocument& doc, const RFConfig& config) {
        doc["cs_absolute"] = config.carrierSenseAbsoluteThresholdDb;
        doc["cs_relative"] = relativeThresholdDb(config.carrierSenseRelativeThreshold);
        doc["logging"] = config.rawLogging;
        doc["min_pulse_us"] = config.rawMinimumPulseUs;
        doc["duration_tol"] = config.rawDurationTolerance;
        doc["frame_gap_us"] = config.rawFrameGapUs;
        doc["min_frame_pulses"] = config.rawMinimumFramePulses;
        doc["emit_throttle_ms"] = config.rawEmitThrottleMs;
    }

    static bool updateField(RFConfig& config, const String& field,
                            const String& value, String& error) {
        if (field == "enabled") return parseBoolean(value, config.enabled, error);
        if (field == "freq") return parseFloat(value, config.frequency, error);
        if (field == "rate") return parseFloat(value, config.bitRate, error);
        if (field == "freq_dev") {
            return parseFloat(value, config.frequencyDeviation, error);
        }
        if (field == "rx_bw") {
            return parseFloat(value, config.receiverBandwidth, error);
        }
        if (field == "power") return parseInteger(value, config.outputPower, error);
        if (field == "preamble") {
            return parseInteger(value, config.preambleLength, error);
        }
        if (field == "rate_tol") {
            return parseInteger(value, config.bitRateTolerance, error);
        }
        if (field == "sync_msb") {
            return parseInteger(value, config.syncWordHigh, error);
        }
        if (field == "sync_lsb") {
            return parseInteger(value, config.syncWordLow, error);
        }
        if (field == "sync_errors") {
            return parseInteger(value, config.maxSyncErrors, error);
        }
        if (field == "sync_enabled") {
            return parseBoolean(value, config.syncWordEnabled, error);
        }
        if (field == "carrier_req") {
            return parseBoolean(value, config.requireCarrierSense, error);
        }
        if (field == "crc_filter") {
            return parseBoolean(value, config.crcFiltering, error);
        }
        if (field == "logging") {
            return parseBoolean(value, config.rawLogging, error);
        }
        if (field == "cs_absolute") {
            return parseInteger(value, config.carrierSenseAbsoluteThresholdDb, error);
        }
        if (field == "cs_relative") {
            return parseRelativeThreshold(value, config.carrierSenseRelativeThreshold, error);
        }
        if (field == "min_pulse_us") {
            return parseInteger(value, config.rawMinimumPulseUs, error);
        }
        if (field == "duration_tol") {
            return parseFloat(value, config.rawDurationTolerance, error);
        }
        if (field == "frame_gap_us") {
            return parseInteger(value, config.rawFrameGapUs, error);
        }
        if (field == "min_frame_pulses") {
            return parseInteger(value, config.rawMinimumFramePulses, error);
        }
        if (field == "emit_throttle_ms") {
            return parseInteger(value, config.rawEmitThrottleMs, error);
        }
        if (field == "modulation") {
            if (value == "ask") config.modulation = RFModulation::ASK_OOK;
            else if (value == "fsk") config.modulation = RFModulation::FSK;
            else return invalidChoice(error);
            return true;
        }
        if (field == "shaping") {
            if (value == "none") config.dataShaping = RFDataShaping::None;
            else if (value == "gaussian_0_5") config.dataShaping = RFDataShaping::Gaussian05;
            else return invalidChoice(error);
            return true;
        }
        if (field == "encoding") {
            if (value == "nrz") config.encoding = RFEncoding::NRZ;
            else if (value == "manchester") config.encoding = RFEncoding::Manchester;
            else if (value == "whitening") config.encoding = RFEncoding::Whitening;
            else return invalidChoice(error);
            return true;
        }
        if (field == "rx_mode") {
            if (value == "idle") config.receiveMode = RFReceiveMode::Idle;
            else if (value == "packet") config.receiveMode = RFReceiveMode::Packet;
            else if (value == "async_direct") config.receiveMode = RFReceiveMode::AsyncDirect;
            else return invalidChoice(error);
            return true;
        }

        error = "unknown field";
        return false;
    }

    static uint8_t relativeThresholdDb(
        CC1101CarrierSenseRelativeThreshold threshold) {
        switch (threshold) {
            case CC1101CarrierSenseRelativeThreshold::Db6: return 6;
            case CC1101CarrierSenseRelativeThreshold::Db10: return 10;
            case CC1101CarrierSenseRelativeThreshold::Db14: return 14;
            default: return 0;
        }
    }

    static bool parseRelativeThreshold(
        const String& value,
        CC1101CarrierSenseRelativeThreshold& threshold,
        String& error) {
        if (value == "0") threshold = CC1101CarrierSenseRelativeThreshold::Disabled;
        else if (value == "6") threshold = CC1101CarrierSenseRelativeThreshold::Db6;
        else if (value == "10") threshold = CC1101CarrierSenseRelativeThreshold::Db10;
        else if (value == "14") threshold = CC1101CarrierSenseRelativeThreshold::Db14;
        else return invalidChoice(error);
        return true;
    }

    static bool invalidChoice(String& error) {
        error = "invalid selection";
        return false;
    }

    static bool parseBoolean(const String& text, bool& output, String& error) {
        if (text == "true" || text == "1") {
            output = true;
            return true;
        }
        if (text == "false" || text == "0") {
            output = false;
            return true;
        }
        error = "invalid boolean value";
        return false;
    }

    static bool parseFloat(const String& text, float& output, String& error) {
        if (text.isEmpty()) {
            error = "value is required";
            return false;
        }
        char* end = nullptr;
        errno = 0;
        const float parsed = std::strtof(text.c_str(), &end);
        if (errno == ERANGE || end == text.c_str() || *end != '\0' ||
            !std::isfinite(parsed)) {
            error = "invalid numeric value";
            return false;
        }
        output = parsed;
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
        const long parsed = std::strtol(text.c_str(), &end, 10);
        if (errno == ERANGE || end == text.c_str() || *end != '\0' ||
            parsed < static_cast<long>(std::numeric_limits<Integer>::min()) ||
            parsed > static_cast<long>(std::numeric_limits<Integer>::max())) {
            error = "integer value is out of range";
            return false;
        }
        output = static_cast<Integer>(parsed);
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

    RFComponent* rf_; // Non-owning pointer
    LazyState<String> statusState_;
    LazyState<DetailState> detailState_;
    LazyState<RFConfig> modemConfigState_;
    LazyState<RFConfig> packetConfigState_;
    LazyState<RFConfig> rawConfigState_;
};

} // namespace WebUI
} // namespace Components
} // namespace DomoticsCore
