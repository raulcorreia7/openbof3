#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned tiles[4];
    unsigned scroll, prompt, primary, secondary;
    int marker;
} TitleFrame;

TitleFrame session_title_frame(int left);
TitleFrame session_title_view(void);

#ifdef __cplusplus
}
#endif
