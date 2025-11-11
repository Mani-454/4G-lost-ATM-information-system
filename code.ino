#include <SPI.h>
#include <MFRC522.h>
#include <SoftwareSerial.h>

// RFID Configuration
#define RST_PIN 9
#define SS_PIN 10

// GSM Configuration
SoftwareSerial sim(2, 3); // RX, TX

// LED and Buzzer Configuration
#define GREEN_LED 4    // Green LED pin
#define RED_LED 5      // Red LED pin
#define BUZZER 6       // Buzzer pin
#define BLUE_LED 7     // Blue LED for OTP indication

// ATM Database Structure
struct ATM {
  String uid;
  String number;
  String registeredNumber;
  bool blocked;
  String alertType; // (not used in the new flow)
};

// Function Prototypes
void sendSMS(String text, String number);
String getUID();
void checkRFID();
void checkSMS();
String extractSender(String header);
void processSMS(String header, String message);
void handleBlockRequest(String sender);
void handleUnblockRequest(String sender);

// Global Variables
MFRC522 mfrc522(SS_PIN, RST_PIN);
const String numbers[] = {"+919110736504", "+918317696487"};

ATM atms[] = {
  {"B3B2CFC9", "1234-5678", "", false, ""},
  {"0E64711", "8765-4321", "", false, ""}
};

// Global variables for OTP process
String currentOTP = "";
int currentATMIndex = -1;
bool waitingForOTP = false;

void setup() {
  Serial.begin(9600);
  sim.begin(9600);
  SPI.begin();
  mfrc522.PCD_Init();
  
  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);
  pinMode(BLUE_LED, OUTPUT);
  pinMode(BUZZER, OUTPUT);
  
  // Initialize all outputs to LOW
  digitalWrite(GREEN_LED, LOW);
  digitalWrite(RED_LED, LOW);
  digitalWrite(BLUE_LED, LOW);
  digitalWrite(BUZZER, LOW);
  
  // Seed the random generator for OTP
  randomSeed(analogRead(0));
  
  delay(7000); // Wait for GSM module initialization

  // Configure GSM module
  sim.println("AT+CMGF=1");  // Set SMS text mode
  delay(1000);
  sim.println("AT+CNMI=2,2,0,0,0");  // Set SMS notifications
  delay(1000);

  // Send startup messages
  for (int i = 0; i < 2; i++) {
    sendSMS("GSM based 4G ATM Lost Alert System is Ready!", numbers[i]);
    delay(5000);
  }
}

void loop() {
  checkSMS();
  checkRFID();
  delay(100);
}

// Turn on/off green and red LEDs
void setLEDs(bool greenState, bool redState) {
  digitalWrite(GREEN_LED, greenState);
  digitalWrite(RED_LED, redState);
}

void checkRFID() {
  if (!mfrc522.PICC_IsNewCardPresent()) return;
  if (!mfrc522.PICC_ReadCardSerial()) return;

  String uid = getUID();
  Serial.print("Scanned UID: ");
  Serial.println(uid);

  for (int i = 0; i < 2; i++) {
    if (atms[i].uid == uid) {
      if (atms[i].registeredNumber == "") {
        Serial.println("ATM not registered. No action.");
        return;
      }
      if (atms[i].blocked) {
        // ATM is blocked: activate red LED and buzzer for 5 seconds
        digitalWrite(RED_LED, HIGH);
        digitalWrite(BUZZER, HIGH);
        delay(5000);
        digitalWrite(RED_LED, LOW);
        digitalWrite(BUZZER, LOW);
        sendSMS("ATM is blocked. Unauthorized access detected!", atms[i].registeredNumber);
        return;
      }
      // Registered and not blocked: initiate OTP process
      if (!waitingForOTP) {
        digitalWrite(BLUE_LED, HIGH); // Turn on blue LED
        currentOTP = String(random(1000, 10000)); // Generate random 4-digit OTP
        waitingForOTP = true;
        currentATMIndex = i;
        sendSMS("Your OTP is: " + currentOTP, atms[i].registeredNumber);
        Serial.println("OTP sent: " + currentOTP);
      }
      return;
    }
  }
  Serial.println("Unknown RFID card");
}

String getUID() {
  String uid = "";
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    uid += String(mfrc522.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  return uid;
}

void checkSMS() {
  while (sim.available()) {
    String buffer = sim.readStringUntil('\n');
    buffer.trim();
    
    if (buffer.startsWith("+CMT:")) {
      String header = buffer;
      delay(50);
      String message = sim.readStringUntil('\n');
      message.trim();
      processSMS(header, message);
    }
  }
}

String extractSender(String header) {
  int firstQuote = header.indexOf('"');
  int secondQuote = header.indexOf('"', firstQuote + 1);
  return header.substring(firstQuote + 1, secondQuote);
}

void processSMS(String header, String message) {
  String sender = extractSender(header);
  message.toUpperCase();
  
  Serial.println("\nNew SMS Received");
  Serial.print("From: ");
  Serial.println(sender);
  Serial.print("Content: ");
  Serial.println(message);
  
  // Handle OTP response if waiting for OTP and sender matches the pending registered number
  if (waitingForOTP && currentATMIndex != -1 && sender == atms[currentATMIndex].registeredNumber) {
    // Expecting a reply in the format "XXXXA" where XXXX is the OTP and last char is A
    if (message.length() == 5 && message.substring(0, 4) == currentOTP && message.charAt(4) == 'A') {
      digitalWrite(BLUE_LED, LOW);    // Turn off blue LED
      setLEDs(HIGH, LOW);             // Turn on green LED to indicate success
      delay(4000);
      setLEDs(LOW, LOW);              // Turn off green LED
      sendSMS("Transaction successful.", sender);
      waitingForOTP = false;
      currentOTP = "";
      currentATMIndex = -1;
      return;
    } else {
      sendSMS("Invalid OTP. Try again.", sender);
      return;
    }
  }
  
  // Handle "H" command (case-insensitive)
  if (message == "H") {
    bool isRegistered = false;
    for (int i = 0; i < 2; i++) {
      if (atms[i].registeredNumber == sender) {
        isRegistered = true;
        break;
      }
    }
    if (!isRegistered) {
      sendSMS("send your code to register new atm", sender);
    } else {
      sendSMS("send 0 to block atm, send 1 to unblock atm", sender);
    }
    return;
  }
  
  // Check if sender is already registered with any ATM
  bool isRegistered = false;
  for (int i = 0; i < 2; i++) {
    if (atms[i].registeredNumber == sender) {
      isRegistered = true;
      break;
    }
  }
  
  // For unregistered users, expect registration tokens:
  if (!isRegistered) {
    if (message == "2B") {  // Token for ATM with UID "B3B2CFC9"
      for (int i = 0; i < 2; i++) {
        if (atms[i].uid == "B3B2CFC9") {
          if (atms[i].registeredNumber == "") {
            atms[i].registeredNumber = sender;
            sendSMS("ATM card 1234-5678 registered successfully!", sender);
          } else {
            sendSMS("ATM card already registered!", sender);
          }
          return;
        }
      }
    } else if (message == "1A") {  // Token for ATM with UID "0E64711"
      for (int i = 0; i < 2; i++) {
        if (atms[i].uid == "0E64711") {
          if (atms[i].registeredNumber == "") {
            atms[i].registeredNumber = sender;
            sendSMS("ATM card 8765-4321 registered successfully!", sender);
          } else {
            sendSMS("ATM card already registered!", sender);
          }
          return;
        }
      }
    } else {
      sendSMS("Invalid command. Send H for options.", sender);
      return;
    }
  }
  
  // For registered users: handle block/unblock commands
  if (isRegistered) {
    if (message == "0") {
      handleBlockRequest(sender);
      return;
    } else if (message == "1") {
      handleUnblockRequest(sender);
      return;
    } else {
      sendSMS("Invalid command. Send H for options.", sender);
      return;
    }
  }
}

void handleBlockRequest(String sender) {
  for (int i = 0; i < 2; i++) {
    if (atms[i].registeredNumber == sender) {
      atms[i].blocked = true;
      sendSMS("ATM blocked successfully!", sender);
      return;
    }
  }
  sendSMS("No ATM registered with this number!", sender);
}

void handleUnblockRequest(String sender) {
  for (int i = 0; i < 2; i++) {
    if (atms[i].registeredNumber == sender) {
      atms[i].blocked = false;
      sendSMS("ATM unblocked successfully!", sender);
      return;
    }
  }
  sendSMS("No ATM registered with this number!", sender);
}

void sendSMS(String text, String number) {
  sim.println("AT+CMGS=\"" + number + "\"");
  delay(1000);
  sim.print(text);
  delay(100);
  sim.write(26); // Ctrl+Z to send the SMS
  delay(1000);
  Serial.println("SMS sent to: " + number);
}
