# Renders UI previews on a PC: make -C tools/preview
SRC := ../../source
CXXFLAGS := -std=c++17 -O1 -Wall -Wextra -I$(SRC)

.PHONY: all
all: build/preview
	@mkdir -p out
	./build/preview
	@for f in out/*.ppm; do python3 -c "from PIL import Image; import sys; im=Image.open(sys.argv[1]); im.resize((im.width*2, im.height*2), Image.NEAREST).save(sys.argv[1][:-4]+'.png')" $$f && rm $$f; done
	@ls out

build/preview: preview.cpp $(wildcard $(SRC)/ui/*.cpp $(SRC)/ui/*.h)
	@mkdir -p build
	$(CC) -O1 -c $(SRC)/third_party/qrcodegen/qrcodegen.c -o build/qrcodegen.o
	$(CXX) $(CXXFLAGS) -o $@ preview.cpp $(SRC)/ui/gfx.cpp $(SRC)/ui/font.cpp $(SRC)/ui/screens.cpp build/qrcodegen.o
