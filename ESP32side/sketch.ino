#include <WiFi.h>
#include <WebServer.h>

const char* ssid = "ESP32_AP";
const char* password = "12345678";

WebServer server(80);

String receivedData = "none";

void handleRoot() {

  String html =
  "<html lang='ja'>"
  "<head><meta charset='UTF-8'></head>"
  "<body>"
  "<h2>ESP32通信テスト</h2>"

  "<input id='msg' type='text' placeholder='メッセージ入力'>"
  "<button onclick='sendData()'>送信</button>"

  "<p>ESP32応答:</p>"
  "<p id='res'></p>"

  "<script>"
  "function sendData(){"
  "let msg = document.getElementById('msg').value;"
  "fetch('/send',{method:'POST',body:msg})"
  ".then(r=>r.text())"
  ".then(t=>document.getElementById('res').innerText=t);"
  "}"
  "</script>"

  "</body></html>";

  server.send(200, "text/html", html);
}

void handleSend() {

  receivedData = server.arg("plain");

  Serial.println("Received:");
  Serial.println(receivedData);

  server.send(200, "text/plain", "ESP32 received: " + receivedData);
}

void setup() {

  Serial.begin(115200);

  WiFi.softAP(ssid, password);

  Serial.println("AP started");
  Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/send", HTTP_POST, handleSend);

  server.begin();
}

void loop() {
  server.handleClient();
}



