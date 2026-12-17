#ifdef IKIGAI_XR_MULTIVIEW
#extension GL_EXT_multiview : require
layout(std140,set=0,binding=5) uniform GuiData { mat4 Projection[2]; } engine_Gui;
#define GUI_PROJECTION engine_Gui.Projection[gl_ViewIndex]
#else
layout(std140,set=0,binding=5) uniform GuiData { mat4 Projection; } engine_Gui;
#define GUI_PROJECTION engine_Gui.Projection
#endif
