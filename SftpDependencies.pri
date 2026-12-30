# 源码集成和静态库使用方必须链接相同的后端，避免误用系统上的旧版 libssh2。
isEmpty(FTK_SFTP_ROOT): FTK_SFTP_ROOT = $$clean_path($$FILETRANSFERKIT_ROOT/3rdparty/Sftp)
INCLUDEPATH += $$quote($$FTK_SFTP_ROOT/include)
win32 {
    msvc: QMAKE_CXXFLAGS += /utf-8
    isEmpty(FTK_SFTP_LIBDIR): FTK_SFTP_LIBDIR = $$FTK_SFTP_ROOT/windows-x86_64/lib
    LIBS += $$quote($$FTK_SFTP_LIBDIR/libssh2.lib) $$quote($$FTK_SFTP_LIBDIR/libcrypto.lib)
    LIBS += -lws2_32 -lcrypt32 -lbcrypt -ladvapi32 -luser32
} else:unix {
    isEmpty(FTK_SFTP_LIBDIR): FTK_SFTP_LIBDIR = $$FTK_SFTP_ROOT/linux-$$QT_ARCH/lib
    LIBS += $$quote($$FTK_SFTP_LIBDIR/libssh2.a) $$quote($$FTK_SFTP_LIBDIR/libcrypto.a)
    LIBS += -ldl -lpthread
}
unix:PRE_TARGETDEPS += $$quote($$FTK_SFTP_LIBDIR/libssh2.a) $$quote($$FTK_SFTP_LIBDIR/libcrypto.a)
