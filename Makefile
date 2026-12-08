# rood-boi builds without the decompilation's Makefile (upstream removed it on 2026-12-06). Builders
# downloaded before 2026-12-08 still run make to check the disc: this does only that, and leaves the
# empty data/ their Linux play folder copies.
PYTHON ?= python3
VPYTHON ?= $(PYTHON)

all:
	$(VPYTHON) pc/tools/check_disc.py
	mkdir -p data
	@echo "All files match"

.PHONY: all
