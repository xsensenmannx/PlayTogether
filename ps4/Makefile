# Native PS4 Play Together / Remote Play / games-library client. The real
# build is tools/build.py; this only keeps the usual make entry points
# available from this directory.
PYTHON ?= python
PKG := dist/PlayTogether-BREW00091.pkg

.PHONY: check hosttest build verify clean

check:
	$(PYTHON) tools/build.py check

hosttest:
	$(PYTHON) tools/hosttest.py

build:
	$(PYTHON) tools/build.py build

verify:
	$(PYTHON) tools/build.py verify $(PKG)

clean:
	rm -rf build dist
