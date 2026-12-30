TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS += filetransferkitlib filetransferclienttest
filetransferkitlib.file = src/FileTransferKitLib.pro
filetransferclienttest.file = examples/filetransferclienttest/filetransferclienttest.pro
filetransferclienttest.depends = filetransferkitlib
