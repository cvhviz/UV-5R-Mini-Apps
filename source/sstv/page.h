/* A page of text, badges and filled boxes drawn again without a blink. The app draws the whole page each time, between PG_Begin and
 * PG_End; what is on the screen already is not touched, what is new is drawn over what was there, and only what is left over is
 * painted with what is under it. Clearing first and drawing then is seen as a blink, and every pixel sent takes power.
 *
 * Before this file: PG_OPS, how many things a page has at most (8 bytes of RAM for each, twice), and K_BG. A box is given before what is
 * on it. Things of one page don't overlap, but for a box and what is on it. */
#ifndef PAGE_H
#define PAGE_H

typedef struct { uint8_t x, y, w, h; uint32_t sig; } PgOp_t;
#define PG_FN    static __attribute__((noinline, unused))   /* one copy: an app has little room */
#define PG_BOX   1u                      /* a filled box: its color in the high half of sig */
#define PG_NEW   2u                      /* not on the screen yet */
#define PG_ROUND 4u                      /* without its four corner pixels */
static PgOp_t  s_pg[2][PG_OPS];
static uint8_t s_pg_n[2], s_pg_cur;

/* the screen was cleared */
static void PG_Reset(void) { s_pg_n[0] = s_pg_n[1] = 0; }
static void PG_Begin(void) { s_pg_cur ^= 1u; s_pg_n[s_pg_cur] = 0; }

/* true: the same was there */
PG_FN bool pg_add(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t sig)
{
	PgOp_t *old = s_pg[s_pg_cur ^ 1u], *o = &s_pg[s_pg_cur][s_pg_n[s_pg_cur]];
	bool was = false;

	for (unsigned i = 0; i < s_pg_n[s_pg_cur ^ 1u] && !was; i++)
		if (old[i].w && old[i].x == x && old[i].y == y && old[i].w == w && old[i].h == h && (old[i].sig & ~PG_NEW) == sig) {
			old[i].w = 0;
			was = true;
		}
	if (s_pg_n[s_pg_cur] < PG_OPS) {
		*o = (PgOp_t){ (uint8_t)x, (uint8_t)y, (uint8_t)w, (uint8_t)h, sig | (sig & PG_BOX && !was ? PG_NEW : 0u) };
		s_pg_n[s_pg_cur]++;
	}
	return was;
}

PG_FN uint32_t pg_hash(const char *s, uint32_t h)
{
	h ^= 2166136261u;
	while (*s)
		h = (h ^ (uint8_t)*s++) * 16777619u;
	return h & ~7u;
}

PG_FN void PG_Text(const char *s, unsigned x, unsigned y, uint16_t fg, uint16_t bg, unsigned scale)
{
	unsigned n = 0;

	while (s[n] && x + 6u * scale * (n + 1u) <= LCD_WIDTH)
		n++;
	if (n && !pg_add(x, y, 6u * scale * n, 8u * scale, pg_hash(s, (uint32_t)fg << 16 | bg)))
		UI_PrintString(s, (uint8_t)x, (uint8_t)y, fg, bg, (uint8_t)scale);
}

PG_FN void PG_Box(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t c, bool round)
{
	(void)pg_add(x, y, w, h, (uint32_t)c << 16 | (round ? PG_ROUND : 0u) | PG_BOX);
}

/* a place the app draws by itself; true: it had it already, with the same sig */
static bool PG_Own(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t sig) { return pg_add(x, y, w, h, sig & ~7u); }

/* tag(): the app's badge. In the round style it has a row more over and under it */
PG_FN uint8_t PG_Tag(uint8_t x, uint8_t y, const char *s, uint16_t fill, uint16_t fg, uint16_t around)
{
	uint8_t w = tag_w(s);
	const PgOp_t *old = s_pg[s_pg_cur ^ 1u];
	bool bare = true;

	if (x + w > LCD_WIDTH)
		return x;
	if (pg_add(x, y - 1u, w, 11, pg_hash(s, (uint32_t)fill << 16 ^ (uint32_t)fg << 8 ^ around)))
		return (uint8_t)(x + w);
	for (unsigned i = 0; i < s_pg_n[s_pg_cur ^ 1u]; i++)
		bare = bare && !(old[i].x == x && old[i].y == y - 1u && old[i].w == w && old[i].h == 11u);
	if (bare) {
		ST7735S_FillRect(x, (uint8_t)(y - 1u), w, 1, around);
		ST7735S_FillRect(x, (uint8_t)(y + 9u), w, 1, around);
	}
	return tag(x, y, s, fill, fg, around);
}

/* something was drawn there without a page: the next one does not take it for its own */
PG_FN void PG_Spoilt(unsigned x, unsigned y, unsigned w, unsigned h)
{
	PgOp_t *o = s_pg[s_pg_cur];

	for (unsigned i = 0; i < s_pg_n[s_pg_cur]; i++)
		if (o[i].x < x + w && x < (unsigned)o[i].x + o[i].w && o[i].y < y + h && y < (unsigned)o[i].y + o[i].h)
			o[i].sig ^= 0x100u;
	if (s_pg_n[s_pg_cur] < PG_OPS)
		o[s_pg_n[s_pg_cur]++] = (PgOp_t){ (uint8_t)x, (uint8_t)y, (uint8_t)w, (uint8_t)h, 0x100u };
}

/* the next edge after at, of a thing from a on, n long (round: also inside its corners) */
PG_FN void pg_edge(unsigned at, unsigned a, unsigned n, bool round, unsigned *end)
{
	unsigned e[4] = { a, a + n, a + 1u, a + n - 1u };

	for (unsigned i = 0; i < (round ? 4u : 2u); i++)
		if (e[i] > at && e[i] < *end)
			*end = e[i];
}

/* what is under the letters and badges of the page, in this place */
PG_FN void pg_paint(unsigned x, unsigned y, unsigned w, unsigned h)
{
	const PgOp_t *o = s_pg[s_pg_cur];
	unsigned n = s_pg_n[s_pg_cur], ye, xe;

	for (unsigned yy = y; yy < y + h; yy = ye) {
		ye = y + h;
		for (unsigned i = 0; i < n; i++)
			if (o[i].x < x + w && x < (unsigned)o[i].x + o[i].w)
				pg_edge(yy, o[i].y, o[i].h, (o[i].sig & PG_ROUND) != 0, &ye);
		for (unsigned xx = x; xx < x + w; xx = xe) {
			uint16_t c = K_BG;
			bool bare = true;
			xe = x + w;
			for (unsigned i = 0; i < n; i++) {
				unsigned dx = xx - o[i].x, dy = yy - o[i].y;
				if (dy >= o[i].h)
					continue;
				pg_edge(xx, o[i].x, o[i].w, (o[i].sig & PG_ROUND) != 0, &xe);
				if (dx >= o[i].w)
					continue;
				bare = (o[i].sig & PG_BOX) != 0;
				if (bare && !(o[i].sig & PG_ROUND && (!dx || dx + 1u == o[i].w) && (!dy || dy + 1u == o[i].h)))
					c = (uint16_t)(o[i].sig >> 16);
			}
			if (bare)
				ST7735S_FillRect((uint8_t)xx, (uint8_t)yy, (uint8_t)(xe - xx), (uint8_t)(ye - yy), c);
		}
	}
}

static void PG_End(void)
{
	PgOp_t *o = s_pg[s_pg_cur ^ 1u];

	for (unsigned i = 0; i < s_pg_n[s_pg_cur ^ 1u]; i++)
		if (o[i].w)
			pg_paint(o[i].x, o[i].y, o[i].w, o[i].h);
	o = s_pg[s_pg_cur];
	for (unsigned i = 0; i < s_pg_n[s_pg_cur]; i++)
		if ((o[i].sig & (PG_BOX | PG_NEW)) == (PG_BOX | PG_NEW))
			pg_paint(o[i].x, o[i].y, o[i].w, o[i].h);
}

#endif
