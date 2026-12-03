#ifndef MUSIC7D_NOW_PLAYING_H
#define MUSIC7D_NOW_PLAYING_H

/* Only the player task draws or retires the shooting-screen overlay. */
void now_playing_update(const char *title, const char *artist, int seconds, int paused);
void now_playing_close(void);

#endif
