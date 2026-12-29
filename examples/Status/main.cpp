#include <Arduino.h>
#include <ESP32Cast.h>
#include <WiFi.h>

// Set these locally. This example only reads status and never launches an app.
static const char *ssid = "";
static const char *password = "";
esp32cast::Sender sender;
esp32cast::ReceiverList displays;

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  if (WiFi.waitForConnectResult() != WL_CONNECTED) {
    Serial.println("Check Wi-Fi configuration");
    return;
  }
  if (!esp32cast::beginDiscovery("cast-example")) return;
  esp32cast::discover(displays);
  for (int i = 0; i < displays.count; ++i)
    Serial.printf("%d. %s\n", i + 1, displays.entries[i].name.c_str());
  if (!displays.count) return;
  // Development mode only: the ephemeral Cast certificate is not authenticated.
  sender.allowUnverifiedPeer();
  sender.open(IPAddress(displays.entries[0].ip));
}

void loop() {
  sender.poll();
  delay(1);
}
