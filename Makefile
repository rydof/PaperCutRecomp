PYTHON ?= python3

.PHONY: test-layout

test-layout:
	$(PYTHON) -m unittest tools.test_nso tools.test_layout -v
