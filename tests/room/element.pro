# RoomCall with the whole core of the app, see tools/test-element.sh
include(../tests.pro)
TARGET = element
# (written as in there, or it would not be found)
SOURCES -= /src/tests/tests.cpp /src/tests/room/../tests.cpp
SOURCES += $$PWD/element.cpp $$SRC/CallRoom.cpp $$SRC/RoomCall.cpp
HEADERS += $$SRC/CallRoom.hpp $$SRC/RoomCall.hpp
LIBS += -lopus
OBJECTS_DIR = element-obj
MOC_DIR = element-moc
