#include <Arduino.h>
#include <DomoticsCore/System.h>
#include <DomoticsCore/Storage.h>

#include "LoraComponent.h"
#include "LoraWebUI.h"
#include "RFComponent.h"
#include "RFWebUI.h"

#define LOG_APP "APP"
using namespace DomoticsCore;
using namespace DomoticsCore::Components;
System* domotics = nullptr;
LoraComponent* loraComponent = nullptr;
RFComponent* rfComponent = nullptr;

namespace {

constexpr uint32_t RF_STORAGE_MAGIC = 0x52464346UL; // "RFCF"
constexpr uint16_t RF_STORAGE_VERSION = 4;

struct StoredRFConfig {
  uint32_t magic = RF_STORAGE_MAGIC;
  uint16_t version = RF_STORAGE_VERSION;
  uint16_t configSize = sizeof(RFConfig);
  RFConfig config;
};

bool loadRFConfig(StorageComponent& storage, RFComponent& rf)
{
  StoredRFConfig stored{};
  const size_t bytesRead = storage.getBlob(
      "rf_config", reinterpret_cast<uint8_t*>(&stored), sizeof(stored));
  if (bytesRead == 0) return false;

  if (bytesRead != sizeof(stored) ||
      stored.magic != RF_STORAGE_MAGIC ||
      stored.version != RF_STORAGE_VERSION ||
      stored.configSize != sizeof(RFConfig)) {
    DLOG_W(LOG_APP, "Ignoring incompatible RF configuration in Storage");
    return false;
  }

  String validationError;
  if (!RFComponent::validateConfig(stored.config, validationError)) {
    DLOG_W(LOG_APP, "Ignoring invalid stored RF configuration: %s",
           validationError.c_str());
    return false;
  }

  if (!rf.setConfig(stored.config)) {
    DLOG_E(LOG_APP, "Failed to apply RF configuration from Storage");
    return false;
  }

  DLOG_I(LOG_APP, "RF configuration loaded from Storage");
  return true;
}

void saveRFConfig(StorageComponent& storage, const RFConfig& config)
{
  StoredRFConfig stored{};
  stored.config = config;
  if (storage.putBlob("rf_config",
                      reinterpret_cast<const uint8_t*>(&stored),
                      sizeof(stored))) {
    DLOG_I(LOG_APP, "RF configuration saved to Storage");
  } else {
    DLOG_E(LOG_APP, "Failed to save RF configuration to Storage");
  }
}

} // anonymous namespace

void setup()
{
  Serial.begin(115200);
  delay(5000);

  SPI.begin();

  SystemConfig config = SystemConfig::minimal();
  config.deviceName = "RFNode";
  config.ledPin = LED_BUILTIN;
  config.ledActiveHigh = false;
  config.wifiSSID = "Manos Internet";
  config.wifiPassword = "manowifi";
  config.enableWebUI = true;
  config.enableStorage = true;
  config.defaultLogLevel = LOG_LEVEL_INFO;
  domotics = new System(config);

  // LoRa Component
  LoraConfig loraConfig;
  loraConfig.frequency = 915.0;
  loraConfig.bandwidth = 125.0;
  loraConfig.spreadingFactor = 9;
  loraConfig.codingRate = 7;
  loraConfig.syncWord = 0x12;
  loraConfig.outputPower = 10;
  loraConfig.preambleLength = 8;
  loraConfig.tcxoVoltage = 1.8f;
  loraConfig.useRegulatorLDO = false;
  auto lora = std::make_unique<LoraComponent>(loraConfig);
  loraComponent = lora.get();
  domotics->getCore().addComponent(std::move(lora));

  // RF Component
  RFConfig rfConfig;
  rfConfig.enabled = true;
  rfConfig.modulation = RFModulation::ASK_OOK;
  rfConfig.frequency = 433.92f;
  rfConfig.bitRate = 4.8f;
  rfConfig.frequencyDeviation = 5.0f;
  rfConfig.receiverBandwidth = 270.0f;
  rfConfig.outputPower = 10;
  rfConfig.preambleLength = 16;
  rfConfig.dataShaping = RFDataShaping::None;
  rfConfig.encoding = RFEncoding::NRZ;
  rfConfig.receiveMode = RFReceiveMode::AsyncDirect;
  rfConfig.rawLogging = true;
  rfConfig.rawMinimumPulseUs = 80;
  rfConfig.rawDurationTolerance = 0.05f;
  rfConfig.rawFrameGapUs = 10000;
  rfConfig.rawMinimumFramePulses = 4;
  rfConfig.rawEmitThrottleMs = 500;
  auto rf = std::make_unique<RFComponent>(rfConfig, RX, TX, SCL);
  rfComponent = rf.get();
  domotics->getCore().addComponent(std::move(rf));

  // Initialize system (AUTOMATIC: WiFi, LED, Console, State management)
  if (!domotics->begin()) {
    DLOG_E(LOG_APP, "System initialization failed!");
    DLOG_E(LOG_APP, "LED will continue blinking to show error state");
    // Don't halt - let loop() run so LED can show error pattern
  } else {
    DLOG_I(LOG_APP, "System initialized successfully!");
  }

  auto* storage = domotics->getCore().getComponent<StorageComponent>("Storage");
  if (storage && rfComponent) {
    loadRFConfig(*storage, *rfComponent);
    rfComponent->setConfigSaveCallback([storage](const RFConfig& savedConfig) {
      saveRFConfig(*storage, savedConfig);
    });
  } else if (!storage) {
    DLOG_W(LOG_APP, "Storage unavailable; RF settings will not persist");
  }

  // Register the composition-based WebUI providers. ProviderRegistry does not
  // own manually registered providers, so these objects must remain alive.
  auto* webui = domotics->getCore().getComponent<WebUIComponent>("WebUI");
  if (webui && loraComponent) {
      static WebUI::LoraWebUI loraWebUI(loraComponent);
      webui->registerProviderWithComponent(&loraWebUI, loraComponent);
  }
  if (webui && rfComponent) {
      static WebUI::RFWebUI rfWebUI(rfComponent);
      webui->registerProviderWithComponent(&rfWebUI, rfComponent);
  }

  // subscribe test
  // domotics->getCore().getEventBus().subscribe("rf/raw", [](const void* payload) {
  //   const char* frame = static_cast<const char*>(payload);
  //   DLOG_I(LOG_APP, "RF Event: rf/raw, Payload: %s", frame ? frame : "<null>");
  // });
}

void loop()
{
  domotics->loop();
  // int state = lora.transmit("hello from esp32-s3");

  // if (state == RADIOLIB_ERR_NONE) {
  //   Log.notice("LoRa TX ok" CR);
  // } else {
  //   Log.error("LoRa TX failed: %d" CR, state);
  // }

  // delay(3000);
}
