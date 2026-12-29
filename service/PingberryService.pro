# The background program that receives messages while the app is closed. Built next to the app by
# tools/build-linux.sh
TEMPLATE = app
TARGET = PingberryService
CONFIG += qt warn_on
QT = core gui network script sql
SRC = $$PWD/../src
INCLUDEPATH += $$SRC $$PWD $$PWD/../include
DEPENDPATH += $$SRC
LIBS += -lbb -lbbsystem -lbbpim -lbps -lunifieddatasourcec -lexif -lssl -lcrypto -L$$PWD/../libs/arm -lolm
# The app has it from its precompiled header
QMAKE_CXXFLAGS += -Wc,-include -Wc,stddef.h
# Qt has to find what is in Tls.cpp
QMAKE_LFLAGS += -Wl,--export-dynamic
OBJECTS_DIR = obj
MOC_DIR = moc
HEADERS += $$PWD/Service.hpp $$PWD/ServerTest.hpp \
    $$SRC/Database.hpp $$SRC/HubTab.hpp $$SRC/MatrixApi.hpp $$SRC/MediaWorker.hpp $$SRC/NetworkWatch.hpp \
    $$SRC/OlmManager.hpp $$SRC/OtherAccounts.hpp $$SRC/SasVerification.hpp $$SRC/Turn.hpp
SOURCES += $$PWD/main.cpp $$PWD/PhotoFile.cpp $$PWD/ServerTest.cpp $$PWD/Service.cpp $$PWD/Tls.cpp \
    $$SRC/AccountFiles.cpp $$SRC/BackupCrypto.cpp $$SRC/CallLink.cpp $$SRC/Database.cpp $$SRC/FrameKeys.cpp \
    $$SRC/HubTab.cpp $$SRC/KeyStore.cpp $$SRC/LockedPicture.cpp $$SRC/LogFile.cpp $$SRC/MatrixApi.cpp $$SRC/MediaFile.cpp \
    $$SRC/MediaWorker.cpp $$SRC/NetworkWatch.cpp $$SRC/OlmManager.cpp $$SRC/OtherAccounts.cpp $$SRC/PhotoCleaner.cpp \
    $$SRC/PhotoScaler.cpp $$SRC/SasVerification.cpp $$SRC/Setup.cpp $$SRC/TimeZoneData.cpp $$SRC/TimeZones.cpp \
    $$SRC/Turn.cpp $$SRC/VideoInfo.cpp
