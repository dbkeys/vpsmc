# Compiler and flags
CXX      = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -pedantic

EXECS = vpsmc rebooter
OBJS  = vpsmc.o rebooter.o vpsmc_lib.o

VPSMC_LIBS    = -lncursesw -lpthread
REBOOTER_LIBS = -lncursesw -lpthread

.PHONY: all clean install uninstall

all: $(EXECS)

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

vpsmc: vpsmc.o vpsmc_lib.o
	$(CXX) $(CXXFLAGS) -o $@ $^ $(VPSMC_LIBS)

rebooter: rebooter.o vpsmc_lib.o
	$(CXX) $(CXXFLAGS) -o $@ $^ $(REBOOTER_LIBS)

install: all
	@echo "Creating ~/vpsmc data and log directories..."
	@mkdir -p ~/vpsmc/logs
	@if [ ! -f ~/vpsmc/servers.json ] && [ -f ./servers.json ]; then \
		echo "Copying example servers.json to ~/vpsmc/"; \
		cp ./servers.json ~/vpsmc/servers.json; \
	fi
	@if [ ! -f ~/vpsmc/vpsmc.conf.json ] && [ -f ./vpsmc.conf.json ]; then \
		echo "Copying vpsmc.conf.json to ~/vpsmc/"; \
		cp ./vpsmc.conf.json ~/vpsmc/vpsmc.conf.json; \
	fi
	@echo "Installing binaries to /usr/local/bin/ (requires sudo)..."
	@sudo cp $(EXECS) /usr/local/bin/
	@echo "Done. Edit ~/vpsmc/servers.json to add your servers."

uninstall:
	@echo "Removing binaries from /usr/local/bin/ (requires sudo)..."
	@sudo rm -f $(addprefix /usr/local/bin/,$(EXECS))
	@echo "Binaries removed. User data in ~/vpsmc/ is not touched."

clean:
	rm -f $(EXECS) $(OBJS)
