#include "string.h"
#include "math.h"
#include "MOGtypes.h"
#include "SDL.h"

#include "drawing.h"
#include "bitmaps.h"
#include "sprites.h"
#include "tiles.h"

#include "mog.h"

#ifdef MOG_IOS
#include <string>
#include <vector>
#include "ios/ios_touch.h"
#include "ios/ios_save.h"
#include "ios/ios_text.h"
#endif

#define MAX_VIEWS	4

/* Vistas: */ 
int logic_dx[MAX_VIEWS] = {640, 0, 0, 0};
int logic_dy[MAX_VIEWS] = {400, 0, 0, 0};
int logic_x[MAX_VIEWS] = {0, 0, 0, 0};
int logic_y[MAX_VIEWS] = {0, 0, 0, 0};

int physic_dx[MAX_VIEWS] = {640, 0, 0, 0};
int physic_dy[MAX_VIEWS] = {400, 0, 0, 0};
int physic_x[MAX_VIEWS] = {0, 0, 0, 0};
int physic_y[MAX_VIEWS] = {0, 0, 0, 0};

/* Variables globales: */ 

extern int SCREEN_X;
extern int SCREEN_Y;
BYTE *buffer_screen = NULL;

extern int pers_x, pers_y;

extern int n_fired_arrows;

#ifdef MOG_IOS
namespace {
struct GameText {
    std::string text;
    int x, y, width, clip_left;
    MogIosTextStyle style;
    bool centered;
};
std::vector<GameText> game_text;
size_t game_text_count;
bool use_native_text;

void present_game_text(int game_left, const MogIosCanvasMapping &m)
{
    static std::vector<MogIosTextVisual> visuals;
    visuals.clear();
    for (size_t i = 0; i < game_text_count; ++i) {
        const GameText &t = game_text[i];
        const int height = TILE_SIZE_Y;
        for (int view = 0; view < MAX_VIEWS; ++view) {
            if (logic_dx[view] <= 0 || logic_dy[view] <= 0) continue;
            const int left = max(logic_x[view], t.clip_left);
            const int top = logic_y[view];
            const int right = logic_x[view] + logic_dx[view];
            const int bottom = top + logic_dy[view];
            const int clip_x = max(left, t.x), clip_y = max(top, t.y);
            const int clip_w = min(right, t.x + t.width) - clip_x;
            const int clip_h = min(bottom, t.y + height) - clip_y;
            if (clip_w <= 0 || clip_h <= 0) continue;
            const float sx = m.sx * physic_dx[view] / logic_dx[view];
            const float sy = m.sy * physic_dy[view] / logic_dy[view];
            const float x0 = (game_left + physic_x[view] - m.x0) * m.sx - logic_x[view] * sx;
            const float y0 = (physic_y[view] - m.y0) * m.sy - logic_y[view] * sy;
            visuals.push_back({t.text.c_str(), x0 + t.x * sx, y0 + t.y * sy, t.width * sx, height * sy,
                               x0 + clip_x * sx, y0 + clip_y * sy, clip_w * sx, clip_h * sy,
                               t.style, t.centered});
        }
    }
    mog_ios_uikit_draw_text(visuals.data(), visuals.size());
}
} // namespace

bool mog_ios_native_text_enabled()
{
    return use_native_text;
}

void mog_ios_clear_text()
{
    game_text_count = 0;
}

void mog_ios_clip_text_left(int x)
{
    for (size_t i = 0; i < game_text_count; ++i) {
        game_text[i].clip_left = max(game_text[i].clip_left, x);
    }
}

void mog_ios_print_text(const char *text, size_t bytes, int x, int y, int width,
                        MogIosTextStyle style, bool centered)
{
    if (!use_native_text || bytes == 0) return;
    if (game_text_count == game_text.size()) game_text.emplace_back();
    GameText &t = game_text[game_text_count++];
    t.text.assign(text, bytes);
    t.x = x;
    t.y = y;
    t.width = width;
    t.clip_left = 0;
    t.style = style;
    t.centered = centered;
}
#endif

void Render(SDL_Surface *surface)
{
	int i;

	/* Reservar buffers: */ 
	if (buffer_screen == NULL) {
		buffer_screen = new BYTE[SCREEN_X * SCREEN_Y];
		if (buffer_screen == NULL) {
			return;
		}
		memset(buffer_screen, 0, SCREEN_X * SCREEN_Y);
	} /* if */ 

#ifdef MOG_IOS
	MogIosCanvasMapping mapping;
	use_native_text = mog_ios_canvas_mapping(&mapping) && mog_ios_uikit_prepare_overlay();
	mog_ios_clear_text();
#endif

	/* Ejecutar un ciclo de juego: */ 
	GameCycle(buffer_screen, SCREEN_X, SCREEN_Y);

#ifdef MOG_IOS
	const int game_left = (surface->w - SCREEN_X) / 2;
	const int scale_bits = 16;
	SDL_FillRect(surface, NULL, SDL_MapRGB(surface->format, 0, 0, 0));
#else
	const int game_left = 0;
	const int scale_bits = 8;
#endif

    // Bloquear la superficie primaria
	if (SDL_MUSTLOCK(surface)) {
		SDL_LockSurface(surface);
	}
	
	// Transferir la imagen de 'buffer_screen' a la memoria de vÌdeo:
	for (i = 0;i < MAX_VIEWS; i++) {
	
		if (logic_dx[i] != 0) {
		
			BYTE *orig, *dest;
		    int y, x, inc_x, inc_y;
			int offsx, offsy;

			/* Vista activa: */ 
			if (logic_dx[i] == physic_dx[i] &&
				logic_dy[i] == physic_dy[i]) {

				for (y = 0;y < physic_dy[i]; y++) {
					orig = buffer_screen + logic_x[i] + (logic_y[i] + y) * SCREEN_X;
					dest = (BYTE *)surface->pixels + game_left + physic_x[i] + (physic_y[i] + y) * surface->pitch;
					memcpy(dest, orig, physic_dx[i]);
				} /* for */ 
			} else {
			
				inc_x = ((logic_dx[i] << scale_bits) / physic_dx[i]);
				inc_y = ((logic_dy[i] << scale_bits) / physic_dy[i]);
				offsy = logic_y[i] << scale_bits;
				
				for (y = 0;y < physic_dy[i]; y++, offsy += inc_y) {
									
					orig = buffer_screen + (offsy >> scale_bits) * SCREEN_X;
					dest = (BYTE *)surface->pixels + game_left + physic_x[i] + (physic_y[i] + y) * surface->pitch;
					offsx = logic_x[i] << scale_bits;
					
					for (x = 0; x < physic_dx[i]; x++, offsx += inc_x) {
						dest[x] = orig[(offsx >> scale_bits)];
					} /* for */ 
				} /* for */ 
			} /* if */ 
		} /* if */ 
	} /* if */ 
		
	// Desbloquear la superficie primaria
	if (SDL_MUSTLOCK(surface)) {
		SDL_UnlockSurface(surface);
	}

#ifdef MOG_IOS
	if (use_native_text) present_game_text(game_left, mapping);
	else mog_ios_uikit_draw_text(nullptr, 0);
	mog_ios_finish_save_frame(buffer_screen, SCREEN_X, surface->format->palette);
#endif

} /* Render */ 



