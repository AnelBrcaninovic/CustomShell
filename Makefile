CC      = gcc
CFLAGS  = -Wall -Wextra -g
TARGET  = mysh

all: $(TARGET)

$(TARGET): shell.c
	$(CC) $(CFLAGS) -o $(TARGET) shell.c -lreadline

clean:
	rm -f $(TARGET)

.PHONY: all clean
