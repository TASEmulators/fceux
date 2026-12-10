typedef struct {
	uint8 r,g,b;
} pal;

enum {
	FCEU_GUI_BLACK = 0,
	FCEU_GUI_DARK_BLUE = 8,
	FCEU_GUI_GREEN = 17,
	FCEU_GUI_RED = 19,
	FCEU_GUI_YELLOW = 21,
	FCEU_GUI_WHITE = 22,
	FCEU_GUI_TEXT_FADE1 = 23,
	FCEU_GUI_TEXT_FADE2,
	FCEU_GUI_TEXT_FADE3,
	FCEU_GUI_TEXT_FADE4,
	FCEU_GUI_TEXT_FADE5
};

extern pal *palo;
void FCEU_ResetPalette(void);

void FCEU_ResetPalette(void);
void FCEU_ResetMessages();
void FCEU_LoadGamePalette(void);
void FCEU_DrawNTSCControlBars(uint8 *XBuf);
