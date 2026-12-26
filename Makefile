default:
	@mkdir -p build
	@cd build && cmake .. && make
	@@cd ..

nox11:
	@mkdir build_nox11
	@cd build_nox11 && cmake -DNO_X11 .. && make
	@cd ..

EMSDK ?= $(HOME)/Desktop/emsdk

wasm:
	@mkdir -p build_wasm
	@cd build_wasm && PATH=$(EMSDK)/upstream/emscripten:$$PATH emcmake cmake .. -DCMAKE_BUILD_TYPE=MinSizeRel && PATH=$(EMSDK)/upstream/emscripten:$$PATH emmake make -j$$(nproc)

clean:
	@rm -rf build*

install:
	@cd build && make install
	@cd ..

install_nox11:
	@cd build_nox11 && make install
	@cd ..