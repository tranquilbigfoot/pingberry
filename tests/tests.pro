# The core of the app, without anything on screen. See tools/test-linux.sh
TEMPLATE = app
TARGET = tests
QT += gui network script sql testlib
CONFIG += debug
# Lets the app log in to Pin::testServer(), without a certificate
DEFINES += PINGBERRY_DRIVER
SRC = $$PWD/../src
INCLUDEPATH += $$SRC $$PWD/../include
# Or a changed header would not compile again what uses it
DEPENDPATH += $$SRC
QMAKE_CXXFLAGS += -std=gnu++98 -w
LIBS += -lolm -lssl -lcrypto -lexif -ldl
OBJECTS_DIR = obj
MOC_DIR = moc
HEADERS += $$SRC/Database.hpp $$SRC/Emoji.hpp $$SRC/MatrixApi.hpp $$SRC/MediaWorker.hpp $$SRC/OlmManager.hpp $$SRC/SasVerification.hpp $$SRC/Turn.hpp
SOURCES += $$PWD/tests.cpp $$PWD/standins.cpp \
    $$SRC/AccountFiles.cpp $$SRC/BackupCrypto.cpp $$SRC/CallLink.cpp $$SRC/Database.cpp $$SRC/Emoji.cpp $$SRC/FrameKeys.cpp $$SRC/LockedPicture.cpp $$SRC/LogFile.cpp \
    $$SRC/MatrixApi.cpp $$SRC/MediaFile.cpp $$SRC/MediaWorker.cpp $$SRC/OlmManager.cpp $$SRC/PhotoCleaner.cpp $$SRC/PhotoScaler.cpp $$SRC/SasVerification.cpp \
    $$SRC/TimeZoneData.cpp $$SRC/TimeZones.cpp $$SRC/Tls.cpp $$SRC/Turn.cpp $$SRC/VideoInfo.cpp
