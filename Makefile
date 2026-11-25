.PHONY: all configure build test verify examples clean

BUILD_DIR ?= build
CMAKE ?= cmake
CTEST ?= ctest

all: build

configure:
	$(CMAKE) -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug \
		-DBUILD_TESTING=ON -DAGENT_SDK_BUILD_EXAMPLES=ON

build: configure
	$(CMAKE) --build $(BUILD_DIR) --parallel

test: build
	$(CTEST) --test-dir $(BUILD_DIR) --output-on-failure

verify:
	./scripts/verify.sh

examples: configure
	$(CMAKE) --build $(BUILD_DIR) --parallel --target agent_sdk_examples

clean:
	rm -rf $(BUILD_DIR)
