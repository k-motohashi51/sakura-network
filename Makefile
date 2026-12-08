.PHONY: all test clean

all:
	@rm -f build/sketch.bin
	./tools/build_sakura.sh
	@mkdir -p build
	@set -e; for ext in elf map bin; do \
		source="ReleaseBin/sakura-network.$$ext"; \
		test -s "$$source"; \
		cp "$$source" "build/sketch.$$ext.tmp"; \
		mv -f "build/sketch.$$ext.tmp" "build/sketch.$$ext"; \
	done

test:
	@set -e; for suite in tests/test_*.sh; do bash "$$suite"; done

clean:
	rm -rf build ReleaseBin
