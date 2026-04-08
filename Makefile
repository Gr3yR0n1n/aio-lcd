CC      = gcc
CFLAGS  = -O2 -Wall -Wextra -Wno-unused-parameter
LDFLAGS = -lusb-1.0
TARGET  = aio-lcd

.PHONY: all clean install

all: $(TARGET)

$(TARGET): aio-lcd.c
	$(CC) $(CFLAGS) -o $(TARGET) aio-lcd.c $(LDFLAGS)

install: $(TARGET)
	install -m 755 $(TARGET) /usr/local/bin/

clean:
	rm -f $(TARGET)
