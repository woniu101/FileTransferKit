isEmpty(FILETRANSFERKIT_ROOT): error("Please set FILETRANSFERKIT_ROOT before including FileTransferKitSources.pri")
QT += core network
CONFIG += c++11
INCLUDEPATH += $$quote($$FILETRANSFERKIT_ROOT/src) $$quote($$FILETRANSFERKIT_ROOT/3rdparty/qftp)
SOURCES += \
    $$FILETRANSFERKIT_ROOT/src/FileTransferClient.cpp \
    $$FILETRANSFERKIT_ROOT/src/SftpSession.cpp \
    $$FILETRANSFERKIT_ROOT/3rdparty/qftp/qftp.cpp \
    $$FILETRANSFERKIT_ROOT/3rdparty/qftp/qurlinfo.cpp
HEADERS += \
    $$FILETRANSFERKIT_ROOT/src/FileTransferClient.h \
    $$FILETRANSFERKIT_ROOT/src/SftpSession.h \
    $$FILETRANSFERKIT_ROOT/3rdparty/qftp/qftp.h \
    $$FILETRANSFERKIT_ROOT/3rdparty/qftp/qurlinfo.h \
    $$FILETRANSFERKIT_ROOT/3rdparty/qftp/keepalive.h
include($$FILETRANSFERKIT_ROOT/SftpDependencies.pri)
