#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>      // or use SD.h
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"

// hardware pins
const int LED_RED = 17;
const int LED_GREEN = 16;
const int BTN1 = 32;
const int BTN2 = 33; // used as "time set substitute"
const int BTN3 = 27;

WebServer server(80);

// IPC
QueueHandle_t commandQueue;
QueueHandle_t eventQueue;
EventGroupHandle_t flags;

enum CommandType { CMD_START_AFTER, CMD_STOP, CMD_QUERY_TIME };
struct Command { CommandType type; uint32_t seconds; };

enum EventType { EVT_BUTTON_PRESS };
struct Event { EventType type; uint8_t id; };

// Scheduler state
enum State { IDLE, COUNTDOWN, ALARM, WAIT_ACK };
volatile State currentState = IDLE;
uint32_t countdownEndMs = 0;

// --- Placeholder audio functions ---
void audioPlay(const char* fname) {
  // queue filename to audio task (or implement direct)
}
void audioStop() {}

// --- Web handlers ---
void handleRoot(){
  String html =
  "<html lang='ja'>"
  "<head><meta charset='UTF-8'></head>"
  "<body>"
  "<h2>ESP32通信テスト</h2>"

  "<input id='msg' type='text' placeholder='メッセージ入力'>"
  "<button onclick='sendData()'>送信</button>"
  "<p id='res'></p>"
  "<script>"
  "function sendData(){"
  "let msg=document.getElementById('msg').value;"
  "fetch('/send',{method:'POST',body:msg})"
  ".then(r=>r.text())"
  ".then(t=>document.getElementById('res').innerText=t);"
  "}"
  "</script>"

  "</body></html>";

  server.send(200,"text/html",html);
}
void handleSend(){
  String body = server.arg("plain");
  Serial.println("recv: " + body);
  if(body == "stop"){
    Command c = {CMD_STOP, 0};
    xQueueSend(commandQueue, &c, 0);
    server.send(200,"text/plain","OK stop");
    return;
  }
  if(body == "time"){
    // reply remaining time synchronously
    if(currentState == COUNTDOWN){
      uint32_t rem = (countdownEndMs > millis()) ? (countdownEndMs - millis())/1000 : 0;
      server.send(200,"text/plain", String(rem));
    } else {
      server.send(200,"text/plain","idle");
    }
    return;
  }
  // number?
  uint32_t s = body.toInt();
  if(s > 0){
    Command c = {CMD_START_AFTER, s};
    xQueueSend(commandQueue, &c, 0);
    server.send(200,"text/plain","scheduled " + String(s));
    return;
  }
  server.send(400,"text/plain","bad");
}

// --- Tasks ---
void WebTask(void* pv){
  server.begin();
  while(true){
    server.handleClient();
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

void ButtonTask(void* pv){
  pinMode(BTN1, INPUT_PULLUP);
  pinMode(BTN2, INPUT_PULLUP);
  pinMode(BTN3, INPUT_PULLUP);
  while(true){
    for(int b=0;b<3;b++){
      int pin = (b==0?BTN1:(b==1?BTN2:BTN3));
      if(digitalRead(pin)==LOW){
        // crude debounce
        vTaskDelay(30/portTICK_PERIOD_MS);
        if(digitalRead(pin)==LOW){
          Event e = {EVT_BUTTON_PRESS, (uint8_t)(b+1)};
          xQueueSend(eventQueue, &e, 0);
          while(digitalRead(pin)==LOW) vTaskDelay(10/portTICK_PERIOD_MS);
        }
      }
    }
    vTaskDelay(10/portTICK_PERIOD_MS);
  }
}

void LedTask(void* pv){
  pinMode(LED_RED, OUTPUT);
  pinMode(LED_GREEN, OUTPUT);
  while(true){
    // Led reacts to flags or state; simple: reflect currentState
    if(currentState==ALARM || currentState==WAIT_ACK){
      digitalWrite(LED_RED, HIGH);
    } else {
      digitalWrite(LED_RED, LOW);
    }
    if(currentState==IDLE){
      digitalWrite(LED_GREEN, LOW);
    } else if(currentState==COUNTDOWN){
      digitalWrite(LED_GREEN, HIGH);
    }
    vTaskDelay(100 / portTICK_PERIOD_MS);
  }
}

void AudioTask(void* pv){
  // implement streaming player that reacts to messages (not shown)
  while(true){
    // handle play/stop requests (placeholder)
    vTaskDelay(100 / portTICK_PERIOD_MS);
  }
}

void SchedulerTask(void* pv){
  Command cmd;
  Event ev;
  while(true){
    // check command queue
    if(xQueueReceive(commandQueue, &cmd, 0) == pdPASS){
      if(cmd.type == CMD_START_AFTER){
        countdownEndMs = millis() + cmd.seconds * 1000UL;
        currentState = COUNTDOWN;
        Serial.println("countdown start");
      } else if(cmd.type == CMD_STOP){
        // stop everything
        audioStop();
        currentState = IDLE;
      }
    }
    // check events
    if(xQueueReceive(eventQueue, &ev, 0) == pdPASS){
      if(ev.type==EVT_BUTTON_PRESS){
        Serial.printf("button %d pressed\n", ev.id);
        // if alarm waiting for ack => stop
        if(currentState==WAIT_ACK || currentState==ALARM){
          audioStop();
          currentState = IDLE; // success path
          Serial.println("alarm cleared by button");
        } else {
          // use Button2 as "simulate time set" etc
          if(ev.id==2){
            // simulate set: schedule 5s later (example)
            Command c2 = {CMD_START_AFTER, 5};
            xQueueSend(commandQueue, &c2, 0);
          } else if(ev.id==3){
            Serial.println("TEST button pressed");
          }
        }
      }
    }
    // countdown tick
    if(currentState==COUNTDOWN){
      if(millis() >= countdownEndMs){
        // start alarm
        currentState = ALARM;
        // audioPlay("/alarm.wav");
        // switch to waiting-for-ack state with deadline
        uint32_t alarmDeadline = millis() + 10000UL; // 10s
        currentState = WAIT_ACK;
        Serial.println("alarm started, waiting for ack");
        // wait loop for ack or timeout (non-blocking)
        while(millis() < alarmDeadline && currentState==WAIT_ACK){
          // poll eventQueue quickly
          if(xQueueReceive(eventQueue, &ev, 100) == pdPASS){
            if(ev.type==EVT_BUTTON_PRESS){
              audioStop();
              currentState = IDLE;
              Serial.println("ack received");
              break;
            }
          }
        }
        if(currentState==WAIT_ACK){
          // timeout: explosion
          // audioPlay("/explosion.wav");
          // keep red LED etc then go back to IDLE after playback
          currentState = IDLE;
        }
      }
    }
    vTaskDelay(20 / portTICK_PERIOD_MS);
  }
}

void setup() {
  Serial.begin(115200);
  LittleFS.begin();

  commandQueue = xQueueCreate(4, sizeof(Command));
  eventQueue = xQueueCreate(8, sizeof(Event));
  flags = xEventGroupCreate();

  WiFi.softAP("ESP32_AP","12345678");

  server.on("/", handleRoot);
  server.on("/send", HTTP_POST, handleSend);

  // create tasks
  xTaskCreatePinnedToCore(WebTask, "WebTask", 4096, NULL, 1, NULL, 0);
  xTaskCreatePinnedToCore(SchedulerTask, "Sched", 4096, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(ButtonTask, "Btn", 2048, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(LedTask, "Led", 2048, NULL, 1, NULL, 1);
  xTaskCreatePinnedToCore(AudioTask, "Audio", 4096, NULL, 1, NULL, 1);
}

void loop() { /* 空 - 全てタスクで動く */ }