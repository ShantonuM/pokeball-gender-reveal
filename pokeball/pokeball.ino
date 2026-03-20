/*******************************************************************************
 * Pokéball Gender Reveal
 * ESP32-WROOM-32 + WS2812B RGB LED ring + 2 capacitive touch pads
 *                + 1 linear actuator (via relay or motor driver)
 *
 * WIRING
 * -----------------------------------------------------------------------------
 * Touch pad A (wife's side)  -  GPIO 4  (T0)
 * Touch pad B (your side)    -  GPIO 0  (T1)
 * WS2812B data line          -  GPIO 14 (via 300-500 ohm series resistor)
 * WS2812B power (VCC)        -  5 V external supply (NOT the 3.3 V rail)
 * WS2812B GND                -  GND (shared with ESP32)
 * Actuator relay / EN pin    -  GPIO 25
 * Common GND                 -  GND
 *
 * NOTES
 * - Touch threshold: lower number = MORE sensitive. Open the Serial monitor,
 *   print touchRead() values, and set TOUCH_THRESHOLD between the open-air
 *   reading (~40-80) and the contact reading (~5-15) of your copper pads.
 * - Set BABY_GENDER to 'F' for a pink reveal, 'M' for a blue reveal.
 * - Set LED_COUNT to the number of pixels on your WS2812B ring
 *   (common sizes: 12, 16, 24).
 * - The WS2812B data line nominally wants 5 V logic. The ESP32 drives 3.3 V,
 *   which works in practice. If you see flickering, add a level shifter
 *   (e.g. 74AHCT125) between GPIO 14 and the ring data line.
 ******************************************************************************/


/*******************************************************************************
 * Includes
 ******************************************************************************/

#include <Adafruit_NeoPixel.h>
#include "BluetoothSerial.h"


/*******************************************************************************
 * Macros
 ******************************************************************************/

#define DEBUG_MODE             1
#define TEST_MODE_TOUCHES      1
#define TEST_MODE_BT_NCD       0
#define TEST_MODE_MACBOOK_BT   0
#define TEST_MODE_ACTUATOR_DIS 0

/* Set 'g' for a pink reveal, 'b' for a blue reveal */
#define BABY_GENDER_GIRL 'g'
#define BABY_GENDER_BOY  'b'

/*
 * Capacitive touch pins.
 * NOTE: Print touchRead() to Serial and set TOUCH_THRESHOLD to sit between
 *       the open-air (~40-80) and contact (~5-15) raw readings of the pads.
 */
#define TOUCH_PIN_A T4     /* GPIO D13  - right pad */
#define TOUCH_PIN_B T5     /* GPIO D12  - left pad */

#if TEST_MODE_TOUCHES
#define TOUCH_THRESHOLD 500
#else
#define TOUCH_THRESHOLD 30 /* lower = more sensitive */
#endif

/*
 * WS2812B ring.
 * The Adafruit_NeoPixel library drives WS2812B LEDs natively via
 * NEO_GRB + NEO_KHZ800 - no changes to the library call are needed.
 */
#define LED_PIN        14  /* Data line - wire via 300-500 ohm series resistor */
#define LED_COUNT      60  /* Number of LEDs on the ring */
#define LED_BRIGHTNESS 180 /* 0-255; reduce if too intense through the acrylic */

/* Linear actuator */
#define ACTUATOR_PIN 25   /* relay IN or motor-driver EN pin */
#define ACTUATOR_MS  5200 /* ms to hold actuator HIGH for full travel        */

/* Animation timing */
#define IDLE_PULSE_MS      2000 /* ms for one full pink->blue->pink sine cycle  */
#define ONE_TOUCH_PULSE_MS 600  /* faster pulse period when one pad is held     */
/* ms both pads must be held before reveal fires */
#define COUNTDOWN_MS       ACTUATOR_MS + 2500
#define BURST_FRAMES       40   /* animation frames in the reveal color burst   */
#define COUNTDOWN_BLINK_MS 333  /* ms per pink/blue blink during countdown      */
#define CELEBRATE_CYCLE_MS 3000 /* ms for one full rainbow spin loop            */

/* TODO: Find Juan's MAC address number */
#if TEST_MODE_MACBOOK_BT
#define BT_APP_CLIENT_ADDR      "84:2F:57:25:54:DE"
#else
#define BT_APP_CLIENT_ADDR      ""
#endif
#define BT_APP_CLIENT_NAME      "gender_reveal_app"
#define BT_POKEBALL_CLIENT_ADDR "B0:CB:D8:E9:77:46"
#define BT_POKEBALL_CLIENT_NAME "pokeball"

#define BT_BEGIN_RETRY_WAIT_DELAY_MSEC      50
#define BT_CONNECTION_RETRY_WAIT_DELAY_MSEC 5000
#define BT_DATA_POLL_SLEEP_DELAY_MSEC       50

#define TOUCH_CHECK_RETRY_DELAY_MSEC        50


/*******************************************************************************
 * Data
 ******************************************************************************/

/*
 * WS2812B ring object.
 * NEO_GRB    - WS2812B uses GRB byte order (not RGB).
 * NEO_KHZ800 - WS2812B runs on the 800 kHz data protocol.
 */
Adafruit_NeoPixel ring(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

/* Fixed color values - populated in setup() once the ring object is ready */
uint32_t color_pink;
uint32_t color_blue;

/* whichever of the above matches BABY_GENDER_GIRL/BOY */
uint32_t color_reveal;

/*
 * State machine.
 * STATE_IDLE       - ring pulses pink/blue waiting for any touch.
 * STATE_ONE_TOUCH  - one pad held; ring pulses faster waiting for second pad.
 * STATE_COUNTDOWN  - both pads held; ring strobes for COUNTDOWN_MS then fires.
 * STATE_REVEAL     - actuator fires, color burst plays once.
 * STATE_CELEBRATE  - rainbow spin loops until power-cycled.
 */
typedef enum
{
  STATE_IDLE,
  STATE_ONE_TOUCH,
  STATE_COUNTDOWN,
  STATE_REVEAL,
  STATE_CELEBRATE

} reveal_state_t;

reveal_state_t state;

unsigned long state_enter_ms; /* millis() recorded when the state last changed */
bool revealed;                /* latches true once the actuator has fired */
bool open_ball;

BluetoothSerial SerialBT;
char            bt_data = 0xFF;
bool            bt_data_recvd = false;


/*******************************************************************************
 * Functions
 ******************************************************************************/

/* Return true if touch pad A is currently being pressed */
static bool pad_a_touched
(
  void
)
{
  int touchVal = touchRead(TOUCH_PIN_A);

  #if DEBUG_MODE
  Serial.print("Left/A touch pad value: ");
  Serial.println(touchVal);
  #endif

  return touchVal < TOUCH_THRESHOLD;
}

/* Return true if touch pad B is currently being pressed */
static bool pad_b_touched
(
  void
)
{
  int touchVal = touchRead(TOUCH_PIN_B);

  #if DEBUG_MODE
  Serial.print("Right/B touch pad value: ");
  Serial.println(touchVal);
  #endif

  return touchVal < TOUCH_THRESHOLD;
}

/* Record the new state and timestamp the transition */
static void set_state
(
  reveal_state_t new_state
)
{
  state = new_state;
  state_enter_ms = millis();
}

/*
 * Write a single blended color to every pixel on the ring.
 * progress 0.0 -> all col_a, progress 1.0 -> all col_b.
 */
static void led_fill_blend
(
  uint32_t col_a,
  uint32_t col_b,
  float    progress
)
{
  uint8_t rA = (col_a >> 16) & 0xFF;
  uint8_t gA = (col_a >> 8) & 0xFF;
  uint8_t bA = col_a & 0xFF;

  uint8_t rB = (col_b >> 16) & 0xFF;
  uint8_t gB = (col_b >> 8) & 0xFF;
  uint8_t bB = col_b & 0xFF;

  uint8_t r = (uint8_t)(rA + progress * (int)(rB - rA));
  uint8_t g = (uint8_t)(gA + progress * (int)(gB - gA));
  uint8_t b = (uint8_t)(bA + progress * (int)(bB - bA));

  ring.fill(ring.Color(r, g, b));
  ring.show();
}

/*
 * Smoothly oscillate the ring between col_a and col_b using a sine wave.
 * cycle_ms sets the period of one full col_a->col_b->col_a oscillation.
 */
static void led_pulse
(
  uint32_t col_a,
  uint32_t col_b,
  uint16_t cycle_ms
)
{
  float t = (float)(millis() % cycle_ms) / cycle_ms;
  float progress = (sin(t * TWO_PI - HALF_PI) + 1.0f) * 0.5f;

  led_fill_blend(col_a, col_b, progress);
}

/*
 * Play a one-shot burst animation in color_reveal: brightness ramps up
 * quickly then fades out over BURST_FRAMES frames at ~30 ms each.
 * Blocks for the duration of the animation (~1.2 s).
 */
static void led_reveal_burst
(
  void
)
{
  int frame;

  for (frame = 0; frame < BURST_FRAMES; frame++)
  {
    float t = (float)frame / BURST_FRAMES;
    float br = (t < 0.3f) ? (t / 0.3f) : (1.0f - (t - 0.3f) / 0.7f);

    uint8_t r = (uint8_t)(((color_reveal >> 16) & 0xFF) * br);
    uint8_t g = (uint8_t)(((color_reveal >> 8) & 0xFF) * br);
    uint8_t b = (uint8_t)((color_reveal & 0xFF) * br);

    ring.fill(ring.Color(r, g, b));
    ring.show();
    delay(30);
  }

  ring.clear();
  ring.show();
}

/*
 * Advance the rainbow spin animation by one frame.
 * Call repeatedly from loop() - does not block.
 */
static void led_rainbow_spin
(
  void
)
{
  int offset = (int)((float)(millis() % CELEBRATE_CYCLE_MS)
                     / CELEBRATE_CYCLE_MS * 256);
  int i;

  for (i = 0; i < LED_COUNT; i++)
  {
    int hue = (i * 256 / LED_COUNT + offset) % 256;
    ring.setPixelColor(i, ring.gamma32(ring.ColorHSV(hue << 8)));
  }

  ring.show();
}

/* Bluetooth callback to handle various BT serial port protocol events */
void bt_cb
(
  esp_spp_cb_event_t  event,
  esp_spp_cb_param_t *param
)
{
  if (ESP_SPP_OPEN_EVT == event)
  {
    /* Client connected */
    #if DEBUG_MODE
    Serial.println("Mobile app client connected!");
    #endif
  }

  else if (ESP_SPP_CLOSE_EVT == event)
  {
    /* Client disconnected - flush */
    SerialBT.disconnect();
    SerialBT.flush();

    #if DEBUG_MODE
    Serial.println("Mobile app client disconnected!");
    #endif
  }
}

/* Initialize BT - called within a task */
void bt_init
(
  void
)
{
  bool bt_inited = false;

  while (!bt_inited)
  {
    #if DEBUG_MODE
    Serial.print("Initializing BT with name: ");
    Serial.println(BT_POKEBALL_CLIENT_NAME);
    #endif

    while (!bt_inited)
    {
      /*
       * Setup BT with pokeball being the slave (second parameter) and disable
       * BLE (third parameter).
       */
      bt_inited = SerialBT.begin(BT_POKEBALL_CLIENT_NAME, false, true);

      if (!bt_inited)
      {
        #if DEBUG_MODE
        Serial.println("BT failed to initialize, retrying");
        #endif

        SerialBT.end();
        vTaskDelay(pdMS_TO_TICKS(BT_BEGIN_RETRY_WAIT_DELAY_MSEC));
      }
      else
      {
        #if DEBUG_MODE
        Serial.print("Successfully initialized BT with name: ");
        Serial.println(BT_POKEBALL_CLIENT_NAME);
        Serial.print("MAC address is: ");
        Serial.println(SerialBT.getBtAddressString());
        #endif

        SerialBT.register_callback(bt_cb);
      }
    }
  }
}

/* Task to connect to the BT app and receive data */
void bt_task
(
  void *arg
)
{
  /* NOTE: The data from the app is a single byte/char */
  char bt_data_prev = '\0';
  int  valid_data_recvd_cnt = 0;

  /* Initialize BT when starting for the first time */
  bt_init();
  
  /* Wait till the BT app client connects */
  while (!SerialBT.connected())
  {
    #if DEBUG_MODE
    Serial.print("Waiting for BT app client to connect: ");
    Serial.println(BT_APP_CLIENT_NAME);
    #endif

    vTaskDelay(pdMS_TO_TICKS(BT_CONNECTION_RETRY_WAIT_DELAY_MSEC));
  }

  while (1)
  {
    if (SerialBT.available() > 0)
    {
      /* Read the command over BT */
      bt_data = SerialBT.read();

      #if DEBUG_MODE
      Serial.print("Data received from app over BT: ");
      Serial.println(bt_data);
      #endif

      if ((bt_data != BABY_GENDER_BOY) && (bt_data != BABY_GENDER_GIRL))
      {
        vTaskDelay(pdMS_TO_TICKS(BT_DATA_POLL_SLEEP_DELAY_MSEC));
        continue;
      }

      /*
       * The app will keep spamming the gender character - only update the
       * global color_reveal if we consistently receive it.
       */
      if (bt_data == bt_data_prev)
      {
        valid_data_recvd_cnt++;

        if (valid_data_recvd_cnt > 50)
        {
          /* Update the global variable so that LEDs can be set for the reveal */
          color_reveal = bt_data == BABY_GENDER_GIRL ? color_pink : color_blue;
          bt_data_recvd = true;

          #if DEBUG_MODE
          Serial.print("[Final] Data received from app over BT: ");
          Serial.println(bt_data);
          #endif

          /* No longer need this task - disconnect BT and delete this task */
          SerialBT.disconnect();
          vTaskDelete(NULL);
          break;
        }
      }

      bt_data_prev = bt_data;
    }

    vTaskDelay(pdMS_TO_TICKS(BT_DATA_POLL_SLEEP_DELAY_MSEC));
  }
}

void led_task
(
  void *arg
)
{
  unsigned long now;
  bool          a, b;

  #if DEBUG_MODE
  Serial.println("led_task: Started; LED strip set to IDLE");
  #endif

  #if !TEST_MODE_BT_NCD
  /* Wait on idle till we receive the BT data */
  while (!bt_data_recvd)
  {
    #if DEBUG_MODE
    Serial.println("led_task: Waiting for BT data; LED strip set to IDLE");
    #endif

    led_pulse(color_pink, color_blue, IDLE_PULSE_MS);
    vTaskDelay(pdMS_TO_TICKS(TOUCH_CHECK_RETRY_DELAY_MSEC));
  }
  #endif

  while (1)
  {
    /* Only read the touch pins if we haven't revealed yet */
    if (!revealed)
    {
      #if DEBUG_MODE
      Serial.print("led_task: BT data received. Color: ");
      Serial.println(bt_data);
      #endif

      a = pad_a_touched();
      b = pad_b_touched();
    }
    now = millis();

    switch (state)
    {
      /*
       * STATE_IDLE - ring pulses slowly between pink and blue.
       * Transition to STATE_ONE_TOUCH as soon as either pad is touched.
       */
      case STATE_IDLE:
        led_pulse(color_pink, color_blue, IDLE_PULSE_MS);

        #if DEBUG_MODE
        Serial.println("LED strip in idle");
        #endif

        if (a || b)
        {
          #if DEBUG_MODE
          Serial.println("One pad touched - waiting for second pad");
          #endif

          set_state(STATE_ONE_TOUCH);
        }
        break;

      /*
       * STATE_ONE_TOUCH - ring pulses faster to indicate partial contact.
       * Release all pads to go back to idle.
       * Touch both pads to begin the countdown.
       */
      case STATE_ONE_TOUCH:
        led_pulse(color_pink, color_blue, ONE_TOUCH_PULSE_MS);

        #if DEBUG_MODE
        Serial.println("One pad touched - waiting for second pad");
        #endif

        if (a && b)
        {
          #if DEBUG_MODE
          Serial.println("Both pads touched - starting countdown.");
          #endif

          set_state(STATE_COUNTDOWN);
        }
        break;

      /* STATE_COUNTDOWN - Ring strobes pink/blue at ~3 Hz to build suspense */
      case STATE_COUNTDOWN:
      {
        open_ball = true;

        /* Sleep for a bit to let the actuator task run */
        vTaskDelay(pdMS_TO_TICKS(10));

        unsigned long phase = (now - state_enter_ms) % COUNTDOWN_BLINK_MS;
        ring.fill(phase < (COUNTDOWN_BLINK_MS / 2) ? color_pink : color_blue);
        ring.show();

        if (now - state_enter_ms >= COUNTDOWN_MS)
        {
          #if DEBUG_MODE
          Serial.println("Countdown complete - triggering reveal.");
          #endif

          revealed = true;
          set_state(STATE_REVEAL);
        }
        break;
      }

      /*
       * STATE_REVEAL - fires the actuator once then plays the color burst.
       * The revealed flag prevents re-entry if loop() ticks again before
       * set_state() moves us to STATE_CELEBRATE.
       */
      case STATE_REVEAL:
        if (revealed)
        {
          /* Play the reveal color burst */
          led_reveal_burst();

          set_state(STATE_CELEBRATE);
        }
        break;

      /*
       * STATE_CELEBRATE - rainbow spin loops indefinitely.
       * Power-cycle the board to reset.
       */
      case STATE_CELEBRATE:
        // led_rainbow_spin();
        led_reveal_burst();
        break;
    }

    vTaskDelay(pdMS_TO_TICKS(TOUCH_CHECK_RETRY_DELAY_MSEC));
  }
}

void actuator_task
(
  void *arg
)
{
  while (!open_ball)
  {
    vTaskDelay(pdMS_TO_TICKS(TOUCH_CHECK_RETRY_DELAY_MSEC));
  }

  #if !TEST_MODE_ACTUATOR_DIS
  /* Drive the actuator to open the ball */
  digitalWrite(ACTUATOR_PIN, HIGH);
  vTaskDelay(pdMS_TO_TICKS(ACTUATOR_MS));
  digitalWrite(ACTUATOR_PIN, LOW);
  #endif

  /* No longer need this task */
  vTaskDelete(NULL);
}

void setup
(
  void
)
{
  #if DEBUG_MODE
  Serial.begin(115200);

  /* Clear the serial console for a clean start */
  for (int i = 0; i < 50; i++)
  {
    Serial.println();
  }
  #endif

  bt_data_recvd = false;

  /*
   * Start a BT task to connect to the app. When we try to do this in loop(),
   * any failure leads to instability in BT connection - causing multiple
   * reboots.
   */
  xTaskCreate(bt_task, "bt_task", 4096, NULL, 1, NULL);

  /* Initialize the WS2812B ring */
  ring.begin();
  ring.setBrightness(LED_BRIGHTNESS);
  ring.clear();
  ring.show();

  /* Cache color values now that the ring object is initialised */
  color_pink = ring.Color(255, 20, 80);
  color_blue = ring.Color(20, 80, 255);
  if (TEST_MODE_BT_NCD)
  {
    randomSeed(analogRead(0));
    bt_data = random(2) ? BABY_GENDER_GIRL : BABY_GENDER_BOY;
    color_reveal = bt_data == BABY_GENDER_GIRL ? color_pink : color_blue;
  }

  /* Start a LED task to manage the LED strip state */
  xTaskCreate(led_task, "led_task", 4096, NULL, 1, NULL);

  /* Set up the actuator output - default LOW (relay open / driver disabled) */
  pinMode(ACTUATOR_PIN, OUTPUT);
  digitalWrite(ACTUATOR_PIN, LOW);

  revealed = open_ball = false;
  set_state(STATE_IDLE);

  /* Start a task to manage the actuator */
  xTaskCreate(actuator_task, "actuator_task", 2048, NULL, 1, NULL);

  #if DEBUG_MODE
  Serial.println("Pokeball ready.");
  #endif
}

void loop
(
  void
)
{
  /* Nothing to do here */
}
