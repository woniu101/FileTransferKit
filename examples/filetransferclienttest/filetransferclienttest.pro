QT -= gui
QT += core network

CONFIG += console c++11
CONFIG -= app_bundle
TEMPLATE = app

TARGET = filetransferclienttest

FILETRANSFERKIT_ROOT = $$clean_path($$PWD/../..)
DESTDIR = $$FILETRANSFERKIT_ROOT/bin
include($$FILETRANSFERKIT_ROOT/FileTransferKit.pri)

SOURCES += main.cpp
