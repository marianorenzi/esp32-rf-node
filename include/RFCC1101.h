#pragma once

/**
 * @file RFCC1101.h
 * @brief CC1101 extension exposing carrier-sense sensitivity controls.
 */

#include <RadioLib.h>

namespace DomoticsCore {
namespace Components {

enum class CC1101CarrierSenseRelativeThreshold : uint8_t {
    Disabled = 0,
    Db6,
    Db10,
    Db14
};

class RFCC1101 : public CC1101 {
public:
    explicit RFCC1101(Module* module) : CC1101(module) {}

    /**
     * Set the signed absolute carrier-sense offset relative to MAGN_TARGET.
     * Valid values are -8 through +7 dB; -8 disables absolute thresholding.
     */
    int16_t setCarrierSenseAbsoluteThreshold(int8_t thresholdDb) {
        if (thresholdDb < -8 || thresholdDb > 7) {
            return RADIOLIB_ERR_INVALID_RSSI_THRESHOLD;
        }
        const uint8_t encoded = static_cast<uint8_t>(thresholdDb) & 0x0F;
        return SPIsetRegValue(RADIOLIB_CC1101_REG_AGCCTRL1,
                              encoded, 3, 0);
    }

    /** Set the relative RSSI-rise threshold used by carrier sense. */
    int16_t setCarrierSenseRelativeThreshold(
        CC1101CarrierSenseRelativeThreshold threshold) {
        uint8_t value = RADIOLIB_CC1101_CARRIER_SENSE_REL_THR_OFF;
        switch (threshold) {
            case CC1101CarrierSenseRelativeThreshold::Disabled:
                break;
            case CC1101CarrierSenseRelativeThreshold::Db6:
                value = RADIOLIB_CC1101_CARRIER_SENSE_REL_THR_6_DB;
                break;
            case CC1101CarrierSenseRelativeThreshold::Db10:
                value = RADIOLIB_CC1101_CARRIER_SENSE_REL_THR_10_DB;
                break;
            case CC1101CarrierSenseRelativeThreshold::Db14:
                value = RADIOLIB_CC1101_CARRIER_SENSE_REL_THR_14_DB;
                break;
            default:
                return RADIOLIB_ERR_INVALID_RSSI_THRESHOLD;
        }
        return SPIsetRegValue(RADIOLIB_CC1101_REG_AGCCTRL1,
                              value, 5, 4);
    }

    int16_t setCarrierSenseThresholds(
        int8_t absoluteThresholdDb,
        CC1101CarrierSenseRelativeThreshold relativeThreshold) {
        int16_t state = setCarrierSenseAbsoluteThreshold(absoluteThresholdDb);
        if (state != RADIOLIB_ERR_NONE) return state;
        return setCarrierSenseRelativeThreshold(relativeThreshold);
    }
};

} // namespace Components
} // namespace DomoticsCore

