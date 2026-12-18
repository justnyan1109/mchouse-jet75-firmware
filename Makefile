# Top-level convenience targets. See README.md / docs/FLASHING.md.
.PHONY: all fw cfgd clean

all: fw cfgd

fw:
	$(MAKE) -C firmware

cfgd:
	$(MAKE) -C cfgd

clean:
	$(MAKE) -C firmware clean
	$(MAKE) -C cfgd clean
