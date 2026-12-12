EE_BIN = WorldCup.elf
EE_OBJS = main.o
EE_LIBS = -lgskit -ldmakit -lpad -lm -lc

all: $(EE_BIN)

clean:
	rm -f $(EE_BIN) $(EE_OBJS)

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
