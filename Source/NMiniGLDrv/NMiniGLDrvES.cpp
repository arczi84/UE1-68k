/*
 * OpenGL ES 2 renderer for AmigaOS (ogles2.library).
 *
 * Same idea as NMiniGLDrv.cpp: the implementation is NOpenGLESDrv, compiled
 * under the NMiniGLDrv package and class names so the INI, the menu and the
 * viewport code need no changes.
 */
#define NOpenGLESDrv NMiniGLDrv
#define UNOpenGLESRenderDevice UNMiniGLRenderDevice

#include "../NOpenGLESDrv/NOpenGLESDrv.cpp"
