CXX = clang++
CXXFLAGS = -std=c++17 -O3 -Wall -Wextra
SDK = reaper-sdk/sdk
PLUGIN = build/reaper_h4n_align.dylib
USERPLUGINS = $(HOME)/Library/Application Support/REAPER/UserPlugins

all: $(PLUGIN)

$(SDK)/reaper_plugin_functions.h:
	git clone --depth 1 https://github.com/justinfrankel/reaper-sdk.git reaper-sdk
	git clone --depth 1 https://github.com/justinfrankel/WDL.git build/wdl-tmp
	mv build/wdl-tmp/WDL reaper-sdk/WDL
	rm -rf build/wdl-tmp

$(PLUGIN): src/main.cpp src/align.cpp src/align.h $(SDK)/reaper_plugin_functions.h
	mkdir -p build
	$(CXX) $(CXXFLAGS) -arch arm64 -arch x86_64 -dynamiclib -isystem $(SDK) -DSWELL_PROVIDED_BY_APP \
		src/main.cpp src/align.cpp -o $@

build/test_align: tests/test_align.cpp src/align.cpp src/align.h
	mkdir -p build
	$(CXX) $(CXXFLAGS) -Isrc tests/test_align.cpp src/align.cpp -o $@

test: build/test_align
	./build/test_align

install: $(PLUGIN)
	mkdir -p "$(USERPLUGINS)"
	cp $(PLUGIN) "$(USERPLUGINS)/"

clean:
	rm -rf build

.PHONY: all test install clean
