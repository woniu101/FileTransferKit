QT -= gui
TEMPLATE = lib
CONFIG += staticlib c++11

TARGET = FileTransferKit
win32:CONFIG(debug, debug|release): TARGET = FileTransferKitd

FILETRANSFERKIT_ROOT = $$clean_path($$PWD/..)
DESTDIR = $$FILETRANSFERKIT_ROOT/lib
include($$FILETRANSFERKIT_ROOT/FileTransferKitSources.pri)
