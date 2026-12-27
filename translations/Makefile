QMAKE_TARGET  = MatrixClient
LRELEASE      = $(QNX_HOST)/usr/bin/lrelease
LOCALES       = de fr es_MX pt_BR vi
QM_DIR        = ../assets/translations

# Extract every qsTr()/tr() string from the QML and C++ sources into the .ts
# files. Adds new strings, keeps existing translations. Needs Node.js only.
update: FORCE
	node ../tools/make-translations.js

# Compile the .ts files into .qm files. The bar packages them because they
# sit in assets/, which bar-descriptor.xml ships whole. Run this before
# building the bar. Needs the BlackBerry 10 SDK (QNX_HOST).
release: FORCE
	mkdir -p $(QM_DIR)
	for loc in $(LOCALES); do \
		$(LRELEASE) $(QMAKE_TARGET)_$$loc.ts -qm $(QM_DIR)/$(QMAKE_TARGET)_$$loc.qm || exit 1; \
	done

FORCE:
