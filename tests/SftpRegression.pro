QT -= gui
CONFIG += console c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = SftpRegression
FILETRANSFERKIT_ROOT = $$clean_path($$PWD/..)
include($$FILETRANSFERKIT_ROOT/FileTransferKit.pri)
SOURCES += SftpRegression.cpp
