#pragma once

/**
 * @file Lora.h
 * @brief DomoticsCore component for an SX1262 LoRa radio driven by RadioLib.
 */

#include <DomoticsCore/IComponent.h>
#include <DomoticsCore/Logger.h>
#include <RadioLib.h>

#include <cmath>
#include <functional>
#include <vector>

namespace DomoticsCore {
namespace Components {

/**
 * @brief Configuration passed directly to SX1262::begin().
 *
 * Defaults match this project's src/lora.cpp. All values can be changed at
 * runtime through LoraWebUI.
 */
struct LoraConfig {
    float frequency = 915.0f;          ///< Carrier frequency in MHz (150-960)
    float bandwidth = 125.0f;          ///< LoRa bandwidth in kHz
    uint8_t spreadingFactor = 9;       ///< Spreading factor (5-12)
    uint8_t codingRate = 7;            ///< Coding-rate denominator (4-8)
    uint8_t syncWord = 0x12;           ///< One-byte LoRa sync word
    int8_t outputPower = 10;           ///< Transmit power in dBm (-9 to 22)
    uint16_t preambleLength = 8;       ///< Preamble length in symbols
    float tcxoVoltage = 1.8f;          ///< DIO3 TCXO voltage; 0 selects XTAL
    bool useRegulatorLDO = false;      ///< true: LDO, false: DC-DC regulator
};

/**
 * @brief DomoticsCore SX1262 component.
 *
 * The default pinout (NSS=41, DIO1=39, NRST=42, BUSY=40) is taken from
 * src/lora.cpp. Applications can provide another pinout to the constructor.
 * The RadioLib instance is exposed for transmit/receive and interrupt APIs.
 */
class LoraComponent : public IComponent {
public:
    using ConfigSaveCallback = std::function<void(const LoraConfig&)>;

    explicit LoraComponent(const LoraConfig& config = LoraConfig(),
                           int cs = 41, int dio1 = 39, int reset = 42,
                           int busy = 40)
        : config_(config), module_(cs, dio1, reset, busy), radio_(&module_) {
        metadata.name = "LoRa";
        metadata.version = "1.0.0";
        metadata.author = "Mariano Renzi";
        metadata.description = "SX1262 LoRa radio using RadioLib";
        metadata.category = "Communication";
        metadata.tags = {"lora", "sx1262", "radio"};
        pinMode(cs, OUTPUT);
        digitalWrite(cs, HIGH);
    }

    std::vector<Dependency> getDependencies() const override { return {}; }

    ComponentStatus begin() override {
        beginCalled_ = true;
        String error;
        if (!validateConfig(config_, error)) {
            initialized_ = false;
            setStatus(ComponentStatus::ConfigError);
            DLOG_E("LORA", "Invalid SX1262 configuration: %s", error.c_str());
            return ComponentStatus::ConfigError;
        }

        DLOG_I("LORA", "Initializing SX1262 at %.3f MHz", config_.frequency);
        lastRadioError_ = beginRadio(config_);
        initialized_ = (lastRadioError_ == RADIOLIB_ERR_NONE);

        const ComponentStatus status = initialized_
            ? ComponentStatus::Success
            : ComponentStatus::HardwareError;
        setStatus(status);

        if (initialized_) {
            DLOG_I("LORA", "SX1262 LoRa ready");
        } else {
            DLOG_E("LORA", "SX1262 begin failed: %d", lastRadioError_);
        }
        return status;
    }

    void loop() override {}

    ComponentStatus shutdown() override {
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

    const char* getTypeKey() const override { return "lora"; }

    /**
     * @brief Apply a complete configuration immediately when the radio is active.
     *
     * If RadioLib rejects the new configuration, the previous configuration is
     * restored and the component remains usable.
     */
    bool setConfig(const LoraConfig& config) {
        String error;
        if (!validateConfig(config, error)) {
            DLOG_W("LORA", "Rejected SX1262 configuration: %s", error.c_str());
            return false;
        }

        if (!beginCalled_) {
            config_ = config;
            if (configSaveCallback_) configSaveCallback_(config_);
            return true;
        }

        const LoraConfig previous = config_;
        const bool wasInitialized = initialized_;
        const int16_t state = beginRadio(config);
        if (state != RADIOLIB_ERR_NONE) {
            DLOG_E("LORA", "SX1262 reconfiguration failed: %d", state);
            const int16_t restoreState = wasInitialized
                ? beginRadio(previous)
                : state;
            initialized_ = wasInitialized && (restoreState == RADIOLIB_ERR_NONE);
            lastRadioError_ = state;
            setStatus(initialized_ ? ComponentStatus::Success
                                   : ComponentStatus::HardwareError);
            if (!initialized_) {
                DLOG_E("LORA", "SX1262 configuration rollback failed: %d", restoreState);
            }
            return false;
        }

        config_ = config;
        initialized_ = true;
        lastRadioError_ = RADIOLIB_ERR_NONE;
        setStatus(ComponentStatus::Success);
        if (configSaveCallback_) configSaveCallback_(config_);
        return true;
    }

    const LoraConfig& getConfig() const { return config_; }
    bool isReady() const { return initialized_; }
    int16_t getLastRadioError() const { return lastRadioError_; }

    SX1262& getRadio() { return radio_; }
    const SX1262& getRadio() const { return radio_; }

    void setConfigSaveCallback(ConfigSaveCallback callback) {
        configSaveCallback_ = callback;
    }

    /** @brief Validate values accepted by RadioLib's SX1262 LoRa modem. */
    static bool validateConfig(const LoraConfig& config, String& error) {
        if (!std::isfinite(config.frequency) ||
            config.frequency < 150.0f || config.frequency > 960.0f) {
            error = "frequency must be between 150 and 960 MHz";
            return false;
        }
        if (!isAllowedBandwidth(config.bandwidth)) {
            error = "unsupported bandwidth";
            return false;
        }
        if (config.spreadingFactor < 5 || config.spreadingFactor > 12) {
            error = "spreading factor must be between 5 and 12";
            return false;
        }
        if (config.codingRate < 4 || config.codingRate > 8) {
            error = "coding rate must be between 4 and 8";
            return false;
        }
        if (config.outputPower < -9 || config.outputPower > 22) {
            error = "output power must be between -9 and 22 dBm";
            return false;
        }
        if (!isAllowedTcxoVoltage(config.tcxoVoltage)) {
            error = "TCXO voltage must be 0, 1.6, 1.7, 1.8, 2.2, 2.4, 2.7, 3.0, or 3.3 V";
            return false;
        }
        error = "";
        return true;
    }

private:
    static bool nearlyEqual(float left, float right) {
        return std::fabs(left - right) <= 0.011f;
    }

    static bool isAllowedBandwidth(float bandwidth) {
        if (!std::isfinite(bandwidth)) return false;
        static constexpr float allowed[] = {
            7.8f, 10.4f, 15.6f, 20.8f, 31.25f,
            41.7f, 62.5f, 125.0f, 250.0f, 500.0f
        };
        for (float value : allowed) {
            if (nearlyEqual(bandwidth, value)) return true;
        }
        return false;
    }

    static bool isAllowedTcxoVoltage(float voltage) {
        if (!std::isfinite(voltage)) return false;
        static constexpr float allowed[] = {
            0.0f, 1.6f, 1.7f, 1.8f, 2.2f,
            2.4f, 2.7f, 3.0f, 3.3f
        };
        for (float value : allowed) {
            if (nearlyEqual(voltage, value)) return true;
        }
        return false;
    }

    int16_t beginRadio(const LoraConfig& config) {
        return radio_.begin(config.frequency,
                            config.bandwidth,
                            config.spreadingFactor,
                            config.codingRate,
                            config.syncWord,
                            config.outputPower,
                            config.preambleLength,
                            config.tcxoVoltage,
                            config.useRegulatorLDO);
    }

    LoraConfig config_;
    Module module_;
    SX1262 radio_;
    ConfigSaveCallback configSaveCallback_;
    int16_t lastRadioError_ = RADIOLIB_ERR_NONE;
    bool initialized_ = false;
    bool beginCalled_ = false;
};

} // namespace Components
} // namespace DomoticsCore
