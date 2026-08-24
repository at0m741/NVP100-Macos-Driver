PROJECT := P100Driver.xcodeproj
SCHEME  := P100Driver
CONFIG  := Debug

.PHONY: all generate build clean rebuild path

all: build

generate:
	xcodegen generate

build: generate
	xcodebuild \
		-project $(PROJECT) \
		-scheme $(SCHEME) \
		-configuration $(CONFIG) \
		CODE_SIGNING_ALLOWED=NO \
		build

clean:
	xcodebuild \
		-project $(PROJECT) \
		-scheme $(SCHEME) \
		-configuration $(CONFIG) \
		clean

rebuild: clean build

path:
	@xcodebuild \
		-project $(PROJECT) \
		-scheme $(SCHEME) \
		-configuration $(CONFIG) \
		-showBuildSettings | \
		awk '/TARGET_BUILD_DIR/ {dir=$$3} /WRAPPER_NAME/ {name=$$3} END {print dir "/" name}'
