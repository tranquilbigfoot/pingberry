#!/bin/bash
# Builds the app for the BB10 simulator, with the remote control of src/Driver.hpp, and
# installs it there. Run it from the project folder, with the environment from README.md.
#   bash tools/sim-build.sh [address of the simulator]
set -e
SIM="${1:-192.168.80.129}"; BAR=x86/Pingberry-sim.bar
mkdir -p x86/o/.obj
cd x86
# The sources are only listed for debug builds there, and the flags are for the phone
qmake.exe -spec "$QNX_TARGET/usr/share/qt4/mkspecs/blackberry-x86-qcc" CONFIG+=debug_and_release \
  CONFIG+=simulator CONFIG+=config_pri_source_group1 CONFIG+=config_pri_assets -o Makefile ../MatrixClient.pro 2>/dev/null
sed -i 's/ -mthumb//g; s/ -mcpu=cortex-a9//g; s/ntoarm-objcopy/ntox86-objcopy/g' Makefile.Release
make.exe -j8 release > build.log 2>&1 || { grep -E 'error:|undefined|cannot find|Error ' build.log | head; exit 1; }
cd ..
trap 'rm -f sim-descriptor.xml' EXIT
sed '0,/Qnx.Elf<.entryPointType>/s|Qnx/Elf</entryPointType>|Qnx/Cascades</entryPointType>|;s|    <configuration name="Simulator-Debug">|    <configuration name="Simulator-Release"><platformArchitecture>x86</platformArchitecture><asset entryPointId="Pingberry" path="x86/o/MatrixClient.so" entry="true" type="Qnx/Elf">MatrixClient.so</asset></configuration>\n&|' bar-descriptor.xml > sim-descriptor.xml
java -cp "$(ls $QNX_HOST/usr/lib/*.jar | tr '\n' ';')" com.qnx.bbt.nativepackager.BarNativePackager \
  -package $BAR sim-descriptor.xml -configuration Simulator-Release -devMode | tail -1
DEPLOY="$(cygpath -w "$QNX_HOST")\\usr\\bin\\blackberry-deploy.bat"
cmd //c "$DEPLOY" -terminateApp -device "$SIM" -password test "$(cygpath -w $BAR)" > /dev/null 2>&1 || true
cmd //c "$DEPLOY" -installApp -launchApp -device "$SIM" -password test "$(cygpath -w $BAR)" 2>&1 | grep -E "result|Error"
