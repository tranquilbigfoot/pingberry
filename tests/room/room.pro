# CallRoom on its own, see tools/test-room.sh
TEMPLATE = app
TARGET = room
QT += network script
QT -= gui
CONFIG += debug
DEFINES += PINGBERRY_DRIVER
SRC = $$PWD/../../src
INCLUDEPATH += $$SRC $$PWD/../../thirdparty/h264swdec/inc $$PWD/../../thirdparty/h264swdec/source
DEPENDPATH += $$SRC
QMAKE_CXXFLAGS += -std=gnu++98 -w
QMAKE_CFLAGS += -std=gnu89 -w
LIBS += -lssl -lcrypto -lopus -lvpx -ldl
OBJECTS_DIR = room-obj
MOC_DIR = room-obj
HEADERS += $$SRC/CallRoom.hpp
SOURCES += $$PWD/room.cpp $$SRC/CallRoom.cpp $$SRC/CallLink.cpp $$SRC/FrameKeys.cpp $$SRC/LockedPicture.cpp $$files($$PWD/../../thirdparty/h264swdec/source/*.c)
