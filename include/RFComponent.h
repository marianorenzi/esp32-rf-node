#pragma once

/**
 * @file RFComponent.h
 * @brief DomoticsCore component for a RadioLib-driven CC1101 radio.
 */

#include <DomoticsCore/IComponent.h>
#include <DomoticsCore/Logger.h>
#include "RFCC1101.h"
#include <esp_cpu.h>
#include <soc/gpio_struct.h>
#include <freertos/FreeRTOS.h>

#include <cmath>
#include <cstddef>
#include <functional>
#include <vector>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>

namespace DomoticsCore {
namespace Components {

enum class RFModulation : uint8_t {
    FSK,
    ASK_OOK
};

enum class RFEncoding : uint8_t {
    NRZ,
    Manchester,
    Whitening
};

enum class RFDataShaping : uint8_t {
    None,
    Gaussian05
};

enum class RFReceiveMode : uint8_t {
    Idle,
    Packet,
    AsyncDirect
};

struct RFRawEdge {
    uint32_t durationCycles;
    bool high;
};

constexpr size_t RF_RAW_RING_CAPACITY = 512;
constexpr size_t RF_RAW_FRAME_CAPACITY = 256;

struct RFISRState {
    portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    volatile RFRawEdge ringBuffer[RF_RAW_RING_CAPACITY];
    volatile size_t head = 0;
    volatile size_t tail = 0;
    volatile bool overflow = false;

    volatile uint32_t lastEdgeCycles = 0;
    volatile bool lastLevel = false;
    volatile bool primed = false;

    volatile uint32_t droppedPulses = 0;
    volatile bool packetReceived = false;

    volatile int gdo0Pin = RADIOLIB_NC;
    volatile int carrierSensePin = RADIOLIB_NC;
};

namespace RFDetail {
    // One program-wide instance even when this header is included by multiple TUs.
    inline RFISRState isrState;
} // namespace RFDetail

namespace {
    /** Global packet ISR: defer FIFO access and logging to RFComponent::loop(). */
    void IRAM_ATTR rfPacketReceivedISR() {
        portENTER_CRITICAL_ISR(&RFDetail::isrState.mux);
        RFDetail::isrState.packetReceived = true;
        portEXIT_CRITICAL_ISR(&RFDetail::isrState.mux);
    }

    /**
     * Global IRAM ISR required by the DomoticsCore ESP32 component guidelines.
     * It only samples the pin and appends to a fixed DRAM ring buffer.
     */
    void IRAM_ATTR rfGdo0ISR() {
        auto& isrState = RFDetail::isrState;
        const uint32_t now = esp_cpu_get_cycle_count();
        portENTER_CRITICAL_ISR(&isrState.mux);
        const int carrierSensePin = isrState.carrierSensePin;
        if (carrierSensePin == RADIOLIB_NC) {
            isrState.primed = false;
            portEXIT_CRITICAL_ISR(&isrState.mux);
            return;
        }
        const bool carrierDetected = carrierSensePin < 32
            ? ((GPIO.in >> carrierSensePin) & 0x01U) != 0
            : ((GPIO.in1.val >> (carrierSensePin - 32)) & 0x01U) != 0;

        if (!carrierDetected) {
            isrState.primed = false;
            portEXIT_CRITICAL_ISR(&isrState.mux);
            return;
        }

        const int gdo0Pin = isrState.gdo0Pin;
        const bool level = gdo0Pin < 32
            ? ((GPIO.in >> gdo0Pin) & 0x01U) != 0
            : ((GPIO.in1.val >> (gdo0Pin - 32)) & 0x01U) != 0;

        if (!isrState.primed) {
            isrState.lastEdgeCycles = now;
            isrState.lastLevel = level;
            isrState.primed = true;
            portEXIT_CRITICAL_ISR(&isrState.mux);
            return;
        }

        const uint32_t duration = now - isrState.lastEdgeCycles;
        const size_t head = isrState.head;
        const size_t next = (head + 1) % RF_RAW_RING_CAPACITY;
        if (next == isrState.tail) {
            isrState.overflow = true;
            isrState.droppedPulses = isrState.droppedPulses + 1;
        } else {
            isrState.ringBuffer[head].durationCycles = duration;
            isrState.ringBuffer[head].high = isrState.lastLevel;
            isrState.head = next;
        }

        isrState.lastEdgeCycles = now;
        isrState.lastLevel = level;
        portEXIT_CRITICAL_ISR(&isrState.mux);
    }
} // anonymous namespace

/**
 * @brief CC1101 configuration.
 *
 * The first six radio parameters are passed to CC1101::begin(). The remaining
 * parameters are applied with RadioLib configuration methods immediately after
 * initialization.
 */
struct RFConfig {
    // Basic CC1101 radio and modem configuration.
    bool enabled = true;
    RFModulation modulation = RFModulation::ASK_OOK;
    float frequency = 433.92f;             ///< MHz
    float bitRate = 4.8f;                  ///< kbps
    float frequencyDeviation = 5.0f;       ///< kHz; ignored by ASK/OOK on air
    float receiverBandwidth = 270.0f;      ///< kHz
    int8_t outputPower = 10;               ///< dBm
    RFDataShaping dataShaping = RFDataShaping::None;
    RFReceiveMode receiveMode = RFReceiveMode::AsyncDirect;

    // Packet receive mode configuration.
    uint8_t preambleLength = 16;            ///< bits
    RFEncoding encoding = RFEncoding::NRZ;
    uint8_t bitRateTolerance = 0;           ///< 0, 3.125, 6.25 or 12.5 percent index
    bool syncWordEnabled = true;
    uint8_t syncWordHigh = 0x12;
    uint8_t syncWordLow = 0xAD;
    uint8_t maxSyncErrors = 0;              ///< 0 or 1
    bool requireCarrierSense = true;
    bool crcFiltering = true;

    // Asynchronous-direct GDO0 pulse capture configuration.
    int8_t carrierSenseAbsoluteThresholdDb = 0; ///< -8 disables; -7..+7 dB offset
    CC1101CarrierSenseRelativeThreshold carrierSenseRelativeThreshold =
        CC1101CarrierSenseRelativeThreshold::Disabled;
    bool rawLogging = true;
    uint16_t rawMinimumPulseUs = 80;        ///< Reject shorter noise pulses
    float rawDurationTolerance = 0.05f;     ///< Tolerance for pulse duration comparison
    uint32_t rawFrameGapUs = 10000;         ///< Silence that terminates a frame
    uint16_t rawMinimumFramePulses = 4;     ///< Reject shorter pulse trains
    uint16_t rawEmitThrottleMs = 500;       ///< Time after an emitted frame expires

    bool operator==(const RFConfig& other) const {
        return enabled == other.enabled &&
               modulation == other.modulation &&
               frequency == other.frequency &&
               bitRate == other.bitRate &&
               frequencyDeviation == other.frequencyDeviation &&
               receiverBandwidth == other.receiverBandwidth &&
               outputPower == other.outputPower &&
               dataShaping == other.dataShaping &&
               receiveMode == other.receiveMode &&
               preambleLength == other.preambleLength &&
               encoding == other.encoding &&
               bitRateTolerance == other.bitRateTolerance &&
               syncWordEnabled == other.syncWordEnabled &&
               syncWordHigh == other.syncWordHigh &&
               syncWordLow == other.syncWordLow &&
               maxSyncErrors == other.maxSyncErrors &&
               requireCarrierSense == other.requireCarrierSense &&
               crcFiltering == other.crcFiltering &&
               carrierSenseAbsoluteThresholdDb == other.carrierSenseAbsoluteThresholdDb &&
               carrierSenseRelativeThreshold == other.carrierSenseRelativeThreshold &&
               rawLogging == other.rawLogging &&
               rawMinimumPulseUs == other.rawMinimumPulseUs &&
               rawDurationTolerance == other.rawDurationTolerance &&
               rawFrameGapUs == other.rawFrameGapUs &&
               rawMinimumFramePulses == other.rawMinimumFramePulses &&
               rawEmitThrottleMs == other.rawEmitThrottleMs;
    }

    bool operator!=(const RFConfig& other) const { return !(*this == other); }
};

/**
 * @brief DomoticsCore CC1101 RF component supporting ASK/OOK and 2-FSK.
 *
 * Default wiring is CS=44, GDO0=43 and GDO2 carrier sense=6 (SCL).
 * The RadioLib object remains available through getRadio() for packet,
 * interrupt, and direct-mode operations.
 */
class RFComponent : public IComponent {
public:
    using ConfigSaveCallback = std::function<void(const RFConfig&)>;

    explicit RFComponent(const RFConfig& config = RFConfig(),
                         int cs = 44,
                         int gdo0 = 43,
                         int gdo2 = 6)
        : config_(config),
          module_(cs, gdo0, RADIOLIB_NC, gdo2),
          radio_(&module_),
          gdo0Pin_(gdo0),
          gdo2Pin_(gdo2) {
        metadata.name = "RF";
        metadata.version = "1.0.0";
        metadata.author = "Mariano Renzi";
        metadata.description = "CC1101 ASK/FSK radio using RadioLib";
        metadata.category = "Communication";
        metadata.tags = {"rf", "cc1101", "ask", "fsk"};
        pinMode(cs, OUTPUT);
        digitalWrite(cs, HIGH);
    }

    std::vector<Dependency> getDependencies() const override { return {}; }

    ComponentStatus begin() override {
        beginCalled_ = true;

        String error;
        if (!validateConfig(config_, error)) {
            initialized_ = false;
            lastRadioError_ = RADIOLIB_ERR_UNKNOWN;
            setStatus(ComponentStatus::ConfigError);
            DLOG_E("RF", "Invalid CC1101 configuration: %s", error.c_str());
            return ComponentStatus::ConfigError;
        }

        if (!config_.enabled) {
            initialized_ = false;
            lastRadioError_ = RADIOLIB_ERR_NONE;
            setStatus(ComponentStatus::Success);
            DLOG_I("RF", "CC1101 component disabled");
            return ComponentStatus::Success;
        }

        DLOG_I("RF", "Initializing CC1101 at %.3f MHz (%s)",
               config_.frequency, modulationToString(config_.modulation));
        lastRadioError_ = applyRadioConfig(config_);
        initialized_ = (lastRadioError_ == RADIOLIB_ERR_NONE);

        const ComponentStatus status = initialized_
            ? ComponentStatus::Success
            : ComponentStatus::HardwareError;
        setStatus(status);

        if (initialized_) {
            DLOG_I("RF", "CC1101 ready in %s mode", receiveModeToString(config_.receiveMode));
        } else {
            DLOG_E("RF", "CC1101 initialization failed: %d", lastRadioError_);
        }
        return status;
    }

    void loop() override {
        if (!initialized_) return;
        switch (config_.receiveMode) {
            case RFReceiveMode::Packet:
                processReceivedPacket();
                break;
            case RFReceiveMode::AsyncDirect:
                processRawPulses();
                break;
            default:
                break;
        }
    }

    ComponentStatus shutdown() override {
        detachRawInterrupt();
        detachPacketInterrupt();
        if (initialized_) {
            const int16_t state = radio_.sleep();
            if (state != RADIOLIB_ERR_NONE) {
                lastRadioError_ = state;
                setStatus(ComponentStatus::HardwareError);
                return ComponentStatus::HardwareError;
            }
        }

        initialized_ = false;
        beginCalled_ = false;
        setStatus(ComponentStatus::Success);
        return ComponentStatus::Success;
    }

    const char* getTypeKey() const override { return "rf"; }

    /**
     * @brief Apply a complete configuration.
     *
     * Active radios are reinitialized because CC1101 modulation and direct-mode
     * changes reset several related registers. If applying a new configuration
     * fails, the previous working configuration is restored.
     */
    bool setConfig(const RFConfig& config) {
        String error;
        if (!validateConfig(config, error)) {
            DLOG_W("RF", "Rejected CC1101 configuration: %s", error.c_str());
            return false;
        }

        if (config == config_) return true;

        if (!beginCalled_) {
            config_ = config;
            if (configSaveCallback_) configSaveCallback_(config_);
            return true;
        }

        const RFConfig previous = config_;
        const bool wasInitialized = initialized_;

        if (!config.enabled) {
            detachRawInterrupt();
            detachPacketInterrupt();
            if (initialized_) radio_.sleep();
            config_ = config;
            initialized_ = false;
            lastRadioError_ = RADIOLIB_ERR_NONE;
            setStatus(ComponentStatus::Success);
            if (configSaveCallback_) configSaveCallback_(config_);
            DLOG_I("RF", "CC1101 disabled by configuration");
            return true;
        }

        const int16_t state = applyRadioConfig(config);
        if (state != RADIOLIB_ERR_NONE) {
            DLOG_E("RF", "CC1101 reconfiguration failed: %d", state);

            const int16_t restoreState = (wasInitialized && previous.enabled)
                ? applyRadioConfig(previous)
                : state;
            initialized_ = wasInitialized && previous.enabled &&
                           (restoreState == RADIOLIB_ERR_NONE);
            lastRadioError_ = state;
            setStatus(initialized_ ? ComponentStatus::Success
                                   : ComponentStatus::HardwareError);

            if (!initialized_ && wasInitialized) {
                DLOG_E("RF", "CC1101 configuration rollback failed: %d", restoreState);
            }
            return false;
        }

        config_ = config;
        initialized_ = true;
        lastRadioError_ = RADIOLIB_ERR_NONE;
        setStatus(ComponentStatus::Success);
        if (configSaveCallback_) configSaveCallback_(config_);
        DLOG_I("RF", "CC1101 configuration updated");
        return true;
    }

    RFConfig getConfig() const { return config_; }
    bool isReady() const { return initialized_; }
    bool isEnabled() const { return config_.enabled; }
    int16_t getLastRadioError() const { return lastRadioError_; }
    uint32_t getRawFrameCount() const { return rawFrameCount_; }
    uint32_t getPacketCount() const { return packetCount_; }
    uint32_t getDroppedRawPulseCount() const {
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        const uint32_t count = RFDetail::isrState.droppedPulses;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
        return count;
    }

    String getStateString() const {
        if (!config_.enabled) return "Disabled";
        if (initialized_) return "Ready";
        if (beginCalled_) return "Error";
        return "Not initialized";
    }

    float getRSSI() {
        return initialized_ ? radio_.getRSSI() : NAN;
    }

    uint8_t getLQI() const {
        return initialized_ ? radio_.getLQI() : 0;
    }

    RFCC1101& getRadio() { return radio_; }
    const RFCC1101& getRadio() const { return radio_; }

    void setConfigSaveCallback(ConfigSaveCallback callback) {
        configSaveCallback_ = callback;
    }

    static const char* modulationToString(RFModulation modulation) {
        return modulation == RFModulation::ASK_OOK ? "ASK/OOK" : "2-FSK";
    }

    static const char* encodingToString(RFEncoding encoding) {
        switch (encoding) {
            case RFEncoding::Manchester: return "Manchester";
            case RFEncoding::Whitening: return "Whitening";
            default: return "NRZ";
        }
    }

    static const char* receiveModeToString(RFReceiveMode mode) {
        switch (mode) {
            case RFReceiveMode::Packet: return "Packet RX";
            case RFReceiveMode::AsyncDirect: return "Async direct RX";
            default: return "Idle";
        }
    }

    static bool validateConfig(const RFConfig& config, String& error) {
        if (!std::isfinite(config.frequency) || !isAllowedFrequency(config.frequency)) {
            error = "frequency must be in 300-348, 387-464, or 779-928 MHz";
            return false;
        }
        if (!std::isfinite(config.bitRate) ||
            config.bitRate < 0.025f || config.bitRate > 600.0f) {
            error = "bit rate must be between 0.025 and 600 kbps";
            return false;
        }
        if (!std::isfinite(config.frequencyDeviation) ||
            config.frequencyDeviation < 1.587f || config.frequencyDeviation > 380.8f) {
            error = "frequency deviation must be between 1.587 and 380.8 kHz";
            return false;
        }
        if (!isAllowedBandwidth(config.receiverBandwidth)) {
            error = "unsupported receiver bandwidth";
            return false;
        }
        if (!isAllowedPower(config.outputPower)) {
            error = "unsupported output power";
            return false;
        }
        if (!isAllowedPreamble(config.preambleLength)) {
            error = "unsupported preamble length";
            return false;
        }
        if (config.bitRateTolerance > 3) {
            error = "bit-rate tolerance index must be between 0 and 3";
            return false;
        }
        if (config.syncWordEnabled &&
            (config.syncWordHigh == 0 || config.syncWordLow == 0)) {
            error = "sync-word bytes cannot be zero";
            return false;
        }
        if (config.maxSyncErrors > 1) {
            error = "maximum sync-word errors must be 0 or 1";
            return false;
        }
        if (config.modulation == RFModulation::ASK_OOK &&
            config.dataShaping != RFDataShaping::None) {
            error = "Gaussian shaping is only available in FSK mode";
            return false;
        }
        if (config.carrierSenseAbsoluteThresholdDb < -8 ||
            config.carrierSenseAbsoluteThresholdDb > 7) {
            error = "carrier-sense absolute threshold must be between -8 and 7 dB";
            return false;
        }
        if (config.carrierSenseRelativeThreshold >
            CC1101CarrierSenseRelativeThreshold::Db14) {
            error = "invalid carrier-sense relative threshold";
            return false;
        }
        if (config.rawMinimumPulseUs < 10 || config.rawMinimumPulseUs > 5000) {
            error = "raw minimum pulse must be between 10 and 5000 us";
            return false;
        }
        if (!std::isfinite(config.rawDurationTolerance) ||
            config.rawDurationTolerance < 0.0f ||
            config.rawDurationTolerance > 1.0f) {
            error = "raw duration tolerance must be between 0 and 1";
            return false;
        }
        if (config.rawFrameGapUs < 500 || config.rawFrameGapUs > 1000000) {
            error = "raw frame gap must be between 500 and 1000000 us";
            return false;
        }
        if (config.rawFrameGapUs <= config.rawMinimumPulseUs) {
            error = "raw frame gap must be longer than the minimum pulse";
            return false;
        }
        if (config.rawMinimumFramePulses < 2 ||
            config.rawMinimumFramePulses > RAW_FRAME_CAPACITY) {
            error = "raw minimum frame size must be between 2 and 256 pulses";
            return false;
        }
        error = "";
        return true;
    }

private:
    struct RawPulse {
        uint32_t durationUs = 0;
        bool high = false;
    };

    static constexpr size_t RAW_FRAME_CAPACITY = RF_RAW_FRAME_CAPACITY;
    struct RawFrame {
        std::array<RawPulse, RAW_FRAME_CAPACITY> pulses = {};
        size_t length = 0;

        bool push(const RawPulse& pulse) {
            if (length >= pulses.size()) return false;
            pulses[length++] = pulse;
            return true;
        }

        void clear() {
            length = 0;
        }

        size_t size() const {
            return length;
        }

        const RawPulse& operator[](size_t index) const {
            return pulses[index];
        }

        RawFrame& operator=(const RawFrame& other) {
            this->pulses = other.pulses;
            this->length = other.length;
            return *this;
        }
    };

    static bool nearlyEqual(float left, float right, float tolerance = 0.55f) {
        return std::fabs(left - right) <= tolerance;
    }

    static bool isAllowedFrequency(float frequency) {
        return (frequency >= 300.0f && frequency <= 348.0f) ||
               (frequency >= 387.0f && frequency <= 464.0f) ||
               (frequency >= 779.0f && frequency <= 928.0f);
    }

    static bool isAllowedBandwidth(float bandwidth) {
        if (!std::isfinite(bandwidth)) return false;
        static constexpr float allowed[] = {
            58.0f, 68.0f, 81.0f, 102.0f, 116.0f, 135.0f,
            162.0f, 203.0f, 232.0f, 270.0f, 325.0f, 406.0f,
            464.0f, 541.0f, 650.0f, 812.0f
        };
        for (float value : allowed) {
            if (nearlyEqual(bandwidth, value)) return true;
        }
        return false;
    }

    static bool isAllowedPower(int8_t power) {
        static constexpr int8_t allowed[] = {-30, -20, -15, -10, 0, 5, 7, 10};
        for (int8_t value : allowed) {
            if (power == value) return true;
        }
        return false;
    }

    static bool isAllowedPreamble(uint8_t length) {
        static constexpr uint8_t allowed[] = {16, 24, 32, 48, 64, 96, 128, 192};
        for (uint8_t value : allowed) {
            if (length == value) return true;
        }
        return false;
    }

    static uint8_t encodingValue(RFEncoding encoding) {
        switch (encoding) {
            case RFEncoding::Manchester: return RADIOLIB_ENCODING_MANCHESTER;
            case RFEncoding::Whitening: return RADIOLIB_ENCODING_WHITENING;
            default: return RADIOLIB_ENCODING_NRZ;
        }
    }

    int16_t applyRadioConfig(const RFConfig& config) {
        detachRawInterrupt();
        detachPacketInterrupt();
        resetRawCapture();

        int16_t state = RADIOLIB_ERR_CHIP_NOT_FOUND;
        state = radio_.begin(config.frequency,
                                config.bitRate,
                                config.frequencyDeviation,
                                config.receiverBandwidth,
                                config.outputPower,
                                config.preambleLength);
        if (state != RADIOLIB_ERR_NONE) return state;

        state = radio_.setOOK(config.modulation == RFModulation::ASK_OOK);
        if (state != RADIOLIB_ERR_NONE) return state;

        state = radio_.setDataShaping(config.dataShaping == RFDataShaping::Gaussian05
                                          ? RADIOLIB_SHAPING_0_5
                                          : RADIOLIB_SHAPING_NONE);
        if (state != RADIOLIB_ERR_NONE) return state;

        state = radio_.setEncoding(encodingValue(config.encoding));
        if (state != RADIOLIB_ERR_NONE) return state;

        state = radio_.setBitRateTolerance(config.bitRateTolerance);
        if (state != RADIOLIB_ERR_NONE) return state;

        if (config.syncWordEnabled) {
            state = radio_.setSyncWord(config.syncWordHigh,
                                       config.syncWordLow,
                                       config.maxSyncErrors,
                                       config.requireCarrierSense);
        } else {
            state = radio_.disableSyncWordFiltering(config.requireCarrierSense);
        }
        if (state != RADIOLIB_ERR_NONE) return state;

        state = radio_.setCrcFiltering(config.crcFiltering);
        if (state != RADIOLIB_ERR_NONE) return state;

        state = radio_.setCarrierSenseThresholds(
            config.carrierSenseAbsoluteThresholdDb,
            config.carrierSenseRelativeThreshold);
        if (state != RADIOLIB_ERR_NONE) return state;

        switch (config.receiveMode) {
            case RFReceiveMode::Packet:
                attachPacketInterrupt();
                state = radio_.startReceive();
                if (state != RADIOLIB_ERR_NONE) detachPacketInterrupt();
                return state;
            case RFReceiveMode::AsyncDirect:
                if (gdo0Pin_ == RADIOLIB_NC || gdo2Pin_ == RADIOLIB_NC) {
                    return RADIOLIB_ERR_INVALID_DIO_PIN;
                }
                state = radio_.setDIOMapping(
                    2, RADIOLIB_CC1101_GDOX_CARRIER_SENSE);
                if (state != RADIOLIB_ERR_NONE) return state;
                state = radio_.receiveDirectAsync();
                if (state == RADIOLIB_ERR_NONE) attachRawInterrupt();
                return state;
            default:
                return radio_.standby();
        }
    }

    void attachPacketInterrupt() {
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        RFDetail::isrState.packetReceived = false;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
        radio_.setPacketReceivedAction(rfPacketReceivedISR);
        packetInterruptAttached_ = true;
    }

    void detachPacketInterrupt() {
        if (!packetInterruptAttached_) return;
        radio_.clearPacketReceivedAction();
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        RFDetail::isrState.packetReceived = false;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
        packetInterruptAttached_ = false;
    }

    void processReceivedPacket() {
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        const bool packetReceived = RFDetail::isrState.packetReceived;
        RFDetail::isrState.packetReceived = false;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
        if (!packetReceived) return;

        const size_t packetLength = radio_.getPacketLength();
        const int16_t state = radio_.readData(packetBuffer_, packetLength);
        ++packetCount_;

        if (state == RADIOLIB_ERR_NONE || state == RADIOLIB_ERR_CRC_MISMATCH) {
            const float rssi = radio_.getRSSI();
            const uint8_t lqi = radio_.getLQI();
            if (state == RADIOLIB_ERR_NONE) {
                DLOG_I("RF", "Packet #%lu: %u bytes, RSSI %.1f dBm, LQI %u",
                       static_cast<unsigned long>(packetCount_),
                       static_cast<unsigned>(packetLength), rssi,
                       static_cast<unsigned>(lqi));
            } else {
                DLOG_W("RF", "Packet #%lu: CRC mismatch, %u bytes, RSSI %.1f dBm, LQI %u",
                       static_cast<unsigned long>(packetCount_),
                       static_cast<unsigned>(packetLength), rssi,
                       static_cast<unsigned>(lqi));
            }
            logPacketHex(packetBuffer_, packetLength);
        } else {
            DLOG_E("RF", "Packet read failed: %d", state);
        }

        lastRadioError_ = state;
        const int16_t restartState = radio_.startReceive();
        if (restartState != RADIOLIB_ERR_NONE) {
            initialized_ = false;
            lastRadioError_ = restartState;
            setStatus(ComponentStatus::HardwareError);
            DLOG_E("RF", "Failed to restart packet reception: %d", restartState);
        }
    }

    void logPacketHex(const uint8_t* data, size_t length) const {
        String line;
        line.reserve(220);
        for (size_t i = 0; i < length; ++i) {
            char byteText[4];
            snprintf(byteText, sizeof(byteText), "%02X", data[i]);
            if (line.length() + 3 > 220) {
                DLOG_I("RF", "Packet HEX %s", line.c_str());
                line = "";
            }
            if (!line.isEmpty()) line += ' ';
            line += byteText;
        }
        if (!line.isEmpty()) DLOG_I("RF", "Packet HEX %s", line.c_str());
    }

    void attachRawInterrupt() {
        pinMode(gdo0Pin_, INPUT);
        pinMode(gdo2Pin_, INPUT);
        const bool carrierDetected = digitalRead(gdo2Pin_) != 0;
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        RFDetail::isrState.head = 0;
        RFDetail::isrState.tail = 0;
        RFDetail::isrState.overflow = false;
        RFDetail::isrState.lastEdgeCycles = esp_cpu_get_cycle_count();
        RFDetail::isrState.lastLevel = digitalRead(gdo0Pin_) != 0;
        RFDetail::isrState.primed = carrierDetected;
        RFDetail::isrState.gdo0Pin = gdo0Pin_;
        RFDetail::isrState.carrierSensePin = gdo2Pin_;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
        radio_.setGdo0Action(rfGdo0ISR, CHANGE);
        rawInterruptAttached_ = true;
    }

    void detachRawInterrupt() {
        if (!rawInterruptAttached_) return;
        radio_.clearGdo0Action();
        rawInterruptAttached_ = false;
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        RFDetail::isrState.primed = false;
        RFDetail::isrState.gdo0Pin = RADIOLIB_NC;
        RFDetail::isrState.carrierSensePin = RADIOLIB_NC;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
    }

    void resetRawCapture() {
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        RFDetail::isrState.head = 0;
        RFDetail::isrState.tail = 0;
        RFDetail::isrState.overflow = false;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
        clearRawCapture();
    }

    void clearRawCapture() {
        rawFrame_.clear();
        lastRawFrame_.clear();
        rawDiscardUntilGap_ = false;
    }

    bool popRawPulse(RawPulse& pulse) {
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        const size_t tail = RFDetail::isrState.tail;
        if (tail == RFDetail::isrState.head) {
            portEXIT_CRITICAL(&RFDetail::isrState.mux);
            return false;
        }
        pulse.durationUs = RFDetail::isrState.ringBuffer[tail].durationCycles / cpuCyclesPerUs_;
        pulse.high = RFDetail::isrState.ringBuffer[tail].high;
        RFDetail::isrState.tail = (tail + 1) % RF_RAW_RING_CAPACITY;
        portEXIT_CRITICAL(&RFDetail::isrState.mux);
        return true;
    }

    void processRawPulses() {
        // handle expired emitted frame
        const uint32_t currentTime = HAL::getMillis();
        if (emittedRawFrameTime_ > 0 && (currentTime - emittedRawFrameTime_) >= config_.rawEmitThrottleMs) {
            emit("rf/raw/expired", "");
            emittedRawFrame_.clear();
            emittedRawFrameTime_ = 0;
        }

        // handle ring buffer overflow
        handleRawOverflow();

        // pop pulses from the ring buffer and build a raw frame
        const uint32_t lastPulseDuration = popRawFrame();

        // process raw frame if a long pulse (gap) was detected
        if (lastPulseDuration >= config_.rawFrameGapUs) {
            if (rawFrame_.size() > 0) {
                processRawFrame();
            }
        }
    }

    void handleRawOverflow() {
        bool overflow = false;

        // check for ring buffer overflow and reset if necessary
        portENTER_CRITICAL(&RFDetail::isrState.mux);
        if (RFDetail::isrState.overflow) {
            overflow = true;
            RFDetail::isrState.overflow = false;
            RFDetail::isrState.tail = RFDetail::isrState.head;
        }
        portEXIT_CRITICAL(&RFDetail::isrState.mux);

        // after isr-safe operation, set flag to discard until gap
        if (overflow) {
            rawDiscardUntilGap_ = true;
            DLOG_W("RF", "RAW GDO0 ring buffer overflow; pulse train discarded");
        }
    }

    uint32_t popRawFrame() {
        uint32_t lastPulseDuration = 0;
        RawPulse pulse;
        while (popRawPulse(pulse)) {
            // check if long pulse (gap) to stop popping pulses
            lastPulseDuration = pulse.durationUs;
            if (lastPulseDuration >= config_.rawFrameGapUs) {
                rawDiscardUntilGap_ = false;
                break;
            }

            // discard pulse until long pulse or gap
            if (rawDiscardUntilGap_) continue;

            // discard short noise pulses
            if (pulse.durationUs < config_.rawMinimumPulseUs) continue;

            // push pulse and check for frame overflow
            if (rawFrame_.push(pulse) == false) {
                const size_t droppedCount = rawFrame_.size() + 1;
                portENTER_CRITICAL(&RFDetail::isrState.mux);
                RFDetail::isrState.droppedPulses += droppedCount;
                portEXIT_CRITICAL(&RFDetail::isrState.mux);
                clearRawCapture();
                rawDiscardUntilGap_ = true;
                DLOG_W("RF", "RAW Frame Overflow: %u pulses discarded", static_cast<unsigned>(droppedCount));
                continue;
            }
        }

        // if no pulses were popped, calculate the time since the last edge
        if (lastPulseDuration == 0) {
            portENTER_CRITICAL(&RFDetail::isrState.mux);
            lastPulseDuration =
                (esp_cpu_get_cycle_count() - RFDetail::isrState.lastEdgeCycles) / cpuCyclesPerUs_;
            portEXIT_CRITICAL(&RFDetail::isrState.mux);
        }

        return lastPulseDuration;
    }

    void processRawFrame() {
        // discard frames that are too short
        if (rawFrame_.size() < config_.rawMinimumFramePulses) {
            clearRawCapture();
            return;
        }

        // log unchecked raw frame
        if (config_.rawLogging) logRawFrame(rawFrame_);

        // emit frame if it is received at least two times in a row
        if (compareRawFrames(rawFrame_, lastRawFrame_)) {
            emitRawFrame(rawFrame_);
        }

        // store the current frame as the last frame
        lastRawFrame_ = rawFrame_;
        rawFrame_.clear();
    }

    void emitRawFrame(const RawFrame& frame) {
        // only emit if the frame is different from the last emitted frame
        if (!compareRawFrames(frame, emittedRawFrame_)) {
            ++rawFrameCount_;
            logRawFrame(frame, true);

            // emit
            String frameString = rawFrameToString(frame);
            emit("rf/raw", frameString.c_str(), frameString.length() + 1, false);

            // store the emitted frame
            emittedRawFrame_ = frame;
        }

        // update the timestamp of the last emitted frame
        emittedRawFrameTime_ = HAL::getMillis();
    }

    void logRawFrame(const RawFrame& frame, bool logCount = false) const {
        if (logCount) {
            DLOG_I("RF", "RAW frame #%lu: %u pulses",
                   static_cast<unsigned long>(rawFrameCount_),
                   static_cast<unsigned>(frame.size()));
        } else {
            DLOG_I("RF", "RAW frame: %u pulses", static_cast<unsigned>(frame.size()));
        }

        static constexpr size_t LOG_CHUNK_LENGTH = 220;
        String line;
        line.reserve(LOG_CHUNK_LENGTH);

        for (size_t i = 0; i < frame.size(); ++i) {
            const String token = String(frame[i].high ? 'H' : 'L') +
                                 String(frame[i].durationUs);

            if (!line.isEmpty() &&
                line.length() + token.length() + 1 > LOG_CHUNK_LENGTH) {
                DLOG_D("RF", "%s", line.c_str());
                line = "";
            }

            if (!line.isEmpty()) line += ' ';
            line += token;
        }

        if (!line.isEmpty()) DLOG_D("RF", "%s", line.c_str());
    }

    String rawFrameToString(const RawFrame& frame) const {
        String result;
        result.reserve(240);
        for (size_t i = 0; i < frame.size(); ++i) {
            if (i > 0) result += ' ';
            result += String(frame[i].high ? 'H' : 'L') +
                      String(frame[i].durationUs);
        }
        return result;
    }

    bool compareRawFrames(const RawFrame& a, const RawFrame& b) const {
        if (a.size() != b.size()) {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].high != b[i].high || !compareDurationTolerance(a[i].durationUs, b[i].durationUs, config_.rawDurationTolerance)) {
                return false;
            }
        }
        return true;
    }

    bool compareDurationTolerance(uint32_t a, uint32_t b, float tolerance) const {
        return std::abs(static_cast<int64_t>(a) - static_cast<int64_t>(b)) <=
               static_cast<int64_t>(std::max(a, b) * tolerance);
    }

    RFConfig config_;
    Module module_;
    RFCC1101 radio_;
    ConfigSaveCallback configSaveCallback_;
    int gdo0Pin_;
    int gdo2Pin_;
    int16_t lastRadioError_ = RADIOLIB_ERR_NONE;
    bool initialized_ = false;
    bool beginCalled_ = false;

    bool rawInterruptAttached_ = false;
    bool packetInterruptAttached_ = false;
    uint8_t packetBuffer_[RADIOLIB_CC1101_MAX_PACKET_LENGTH]{};
    uint32_t packetCount_ = 0;
    uint32_t cpuCyclesPerUs_ = F_CPU / 1000000UL;
    RawFrame rawFrame_;
    RawFrame lastRawFrame_;
    RawFrame emittedRawFrame_;
    uint32_t emittedRawFrameTime_ = 0;
    bool rawDiscardUntilGap_ = false;
    uint32_t rawFrameCount_ = 0;
};

} // namespace Components
} // namespace DomoticsCore
