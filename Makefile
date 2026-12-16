# Build cu arduino-cli (core-uri: arduino:avr, esp32:esp32 3.3.x).
#   make deps                 instaleaza bibliotecile
#   make all                  compileaza toate statiile
#   make test                 teste pe host (flag C++ vs Python)
#   make upload-alice PORT=/dev/ttyACM0
#   make upload-screen PORT=/dev/ttyUSB0  ecranul lui Eve (Plusivo ESP32 + TFT)
#   make monitor PORT=/dev/ttyACM0

CLI       := arduino-cli
LIBS      := --libraries libraries
FQBN_UNO  := arduino:avr:uno
FQBN_BANK := esp32:esp32:esp32
# CDCOnBoot=cdc: altfel Serial merge pe pinii UART si Eve nu scrie nimic pe USB
FQBN_C3   := esp32:esp32:esp32c3:CDCOnBoot=cdc
PORT      ?= /dev/ttyACM0
BAUD      ?= 115200

SKETCHES  := photon bank alice bob eve screen
DIR_photon := photon-splitter
DIR_bank   := quantum-bank
DIR_alice  := eve/alice
DIR_bob    := eve/bob
DIR_eve    := eve/eve
DIR_screen := eve/screen
FQBN_photon := $(FQBN_UNO)
FQBN_bank   := $(FQBN_BANK)
FQBN_alice  := $(FQBN_C3)
FQBN_bob    := $(FQBN_C3)
FQBN_eve    := $(FQBN_C3)
FQBN_screen := $(FQBN_BANK)
# sketch-urile care includ secrets.h
SECRETS   := photon-splitter quantum-bank eve/alice eve/bob eve/eve

.PHONY: all deps test monitor secrets $(SKETCHES) $(addprefix upload-,$(SKETCHES))

all: $(SKETCHES)

deps:
	$(CLI) core install arduino:avr esp32:esp32
	$(CLI) lib install "Adafruit NeoPixel" "LiquidCrystal" "MFRC522" "U8g2" "Adafruit ILI9341" "XPT2046_Touchscreen"

test:
	tests/host/run.sh

secrets:
	@for d in $(SECRETS); do \
		test -f $$d/secrets.h || { echo "LIPSESTE $$d/secrets.h: cp $$d/secrets.example.h $$d/secrets.h si pune secretul"; exit 1; }; \
	done

$(SKETCHES): secrets
	$(CLI) compile -b $(FQBN_$@) $(LIBS) --output-dir build/$@ $(DIR_$@)

$(addprefix upload-,$(SKETCHES)): upload-%: %
	$(CLI) upload -b $(FQBN_$*) -p $(PORT) --input-dir build/$* $(DIR_$*)

monitor:
	$(CLI) monitor -p $(PORT) -c baudrate=$(BAUD)
