/* nacjp.c と nacui.c で共有するもの */
#pragma once
#include <windows.h>
#include <stdint.h>

extern char g_dir[MAX_PATH];   /* NacJP フォルダ (末尾 \) */
uint64_t fnv(const void *p, size_t n);
#ifdef NACJP_TEST
void jlog(const char *fmt, ...);
#else
#define jlog(...) ((void)0)
#endif

/* 取り込み表の書き換え */
int hook_iat(HMODULE m, const char *dll, const char *fn, void *nf, void **old);

/* nacui.c: 会話ログと画面の文字 (Dear ImGui) */
void ui_init(HMODULE exe);
int log_active(void);                       /* 会話ログの受け口を差し替えたか */
int log_en_recent(const char *en, int n);   /* その英文 (空白を除く) が前に照らした後に届いたか */
void log_mark(void);                        /* 照らし終えた */
int game_tr(const char *s, int n, char *out, int max);   /* ゲームの表で短い語を引く */
void log_write(const uint32_t *s, int n);   /* 段落を日本語で書き込む */
