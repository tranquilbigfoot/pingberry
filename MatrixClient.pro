APP_NAME = MatrixClient

CONFIG += qt warn_on cascades10

LIBS += -lbbsystem -lbbcascadespickers -lbbpim -lbbmultimedia -lbbutility -lexif -lbbplatform -lbbdevice -lmmrndclient -lscreen -lunifieddatasourcec -lasound -laudio_manager -lssl -lcrypto -lcamapi

QT += network script sql multimedia

INCLUDEPATH += include include/opus include/ogg include/opusfile thirdparty/h264swdec/inc thirdparty/vpx/inc

device {
    LIBS += -L../libs/arm -lolm
    LIBS += -L../libs/arm -lopusfile -lopus -logg
    LIBS += -L../thirdparty/h264swdec -lh264swdec
    LIBS += -L../thirdparty/vpx -lvpx
}

simulator {
    LIBS += -L../libs/x86 -lolm
    LIBS += -L../libs/x86 -lopusfile -lopus -logg
    LIBS += -L../thirdparty/h264swdec/x86 -lh264swdec
    LIBS += -L../thirdparty/vpx/x86 -lvpx
}

# Remote control for tests and screenshots, never on a phone. See src/Driver.hpp
simulator {
    DEFINES += PINGBERRY_DRIVER
    HEADERS += $$PWD/src/Driver.hpp
}

include(config.pri)
