isEmpty(FILETRANSFERKIT_ROOT): error("Please set FILETRANSFERKIT_ROOT before including FileTransferKit.pri")
QT += core network
CONFIG += c++11
INCLUDEPATH += $$quote($$FILETRANSFERKIT_ROOT/src)
unix:LIBS += $$quote($$FILETRANSFERKIT_ROOT/lib/libFileTransferKit.a)
win32:CONFIG(release, debug|release): LIBS += $$quote($$FILETRANSFERKIT_ROOT/lib/FileTransferKit.lib)
else:win32: LIBS += $$quote($$FILETRANSFERKIT_ROOT/lib/FileTransferKitd.lib)
unix:PRE_TARGETDEPS += $$quote($$FILETRANSFERKIT_ROOT/lib/libFileTransferKit.a)
include($$FILETRANSFERKIT_ROOT/SftpDependencies.pri)
