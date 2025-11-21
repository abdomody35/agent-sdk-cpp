.PHONY: build clean

BUILD_DIR = build

build:
	mkdir -p $(BUILD_DIR)
	cd $(BUILD_DIR) && cmake ..
	cd $(BUILD_DIR) && cmake --build .

clean:
	rm -rf $(BUILD_DIR)
