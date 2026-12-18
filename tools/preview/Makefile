# Renders UI previews on a PC: make -C tools/preview
# With your own games: make -C tools/preview ROMS=/path/to/roms
SRC := ../../source
CXXFLAGS := -std=c++17 -O1 -Wall -Wextra -I$(SRC)

.PHONY: all
all: build/preview
	@mkdir -p out build/icons
	@python3 icons.py icons build/icons
	./build/preview "$(ROMS)"
	@ls out

build/preview: preview.cpp $(wildcard $(SRC)/ui/*.cpp $(SRC)/ui/*.h)
	@mkdir -p build
	$(CC) -O1 -c $(SRC)/third_party/qrcodegen/qrcodegen.c -o build/qrcodegen.o
	$(CXX) $(CXXFLAGS) -o $@ preview.cpp $(SRC)/ui/gfx.cpp $(SRC)/ui/font.cpp $(SRC)/ui/screens.cpp $(SRC)/ui/game_icon.cpp build/qrcodegen.o
