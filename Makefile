PYTHON ?= python3
GEN ?= generated

.PHONY: test-layout test-imports test-lift test-gen gen gen-objs

test-layout:
	$(PYTHON) -m unittest tools.test_nso tools.test_layout -v

test-imports:
	$(PYTHON) -m unittest tools.test_imports -v

test-lift:
	$(PYTHON) -m unittest tools.test_lift -v

test-gen:
	$(PYTHON) -m unittest tools.test_gen -v

gen:
	$(PYTHON) tools/gen.py extracted/exefs $(GEN)

gen-objs: gen
