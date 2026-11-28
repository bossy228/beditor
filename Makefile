CFLAGS = -Wall -Wextra -pedantic -std=c99
beditor:
	cc beditor.c -o beditor $(CFLAGS)
