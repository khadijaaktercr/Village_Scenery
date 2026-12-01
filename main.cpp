#include <GL/freeglut.h>
#include <cmath>
#include <cstdlib>
#include <vector>
#include <algorithm>
using namespace std;

// ---------------------------------------------------------------- constants
const int   W = 1200, H = 700;          // logical world size
const float HORIZON = 336;              // where hills meet the sky
const float PI = 3.14159265f;

// ---------------------------------------------------------------- colours
struct C { float r, g, b; };
C hexc(unsigned h) { return { ((h >> 16) & 255) / 255.f, ((h >> 8) & 255) / 255.f, (h & 255) / 255.f }; }
C mixc(C a, C b, float t) { return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
float clamp01(float v) { return max(0.f, min(1.f, v)); }
float frand() { return rand() / (float)RAND_MAX; }

// time of day: 0 = sunrise, 0.25 = noon, 0.5 = sunset, 0.75 = midnight
float tod = 0.02f, targetTod = 0.02f, gT = 0;
int   mode = 4;                          // 0..3 fixed time, 4 = auto
C     skyTop, skyBot, amb;               // current sky colours and ambient light tint
float dark = 0;                          // 0 = bright day, 1 = full night

struct K { C top, bot, amb; float dark; };
K keys[4] = {
    { hexc(0x6a8fd8), hexc(0xffb27a), hexc(0xffdcbf), 0.25f },   // sunrise
    { hexc(0x3f9be8), hexc(0xcdeeff), {1, 1, 1},      0.00f },   // day
    { hexc(0x5a5aa8), hexc(0xff7f5a), hexc(0xffb399), 0.30f },   // sunset
    { hexc(0x070b2a), hexc(0x2a2f6a), {0.38f, 0.42f, 0.70f}, 1.0f } // night
};

void updateSkyState() {
    float f = tod * 4;
    int i = ((int)f) % 4;
    float u = f - floorf(f);
    u = u * u * (3 - 2 * u);
    K &a = keys[i], &b = keys[(i + 1) % 4];
    skyTop = mixc(a.top, b.top, u);
    skyBot = mixc(a.bot, b.bot, u);
    amb    = mixc(a.amb, b.amb, u);
    dark   = a.dark + (b.dark - a.dark) * u;
}

// colour affected by ambient light (everything in the scene uses this)
C T(unsigned h) { C c = hexc(h); return { c.r * amb.r, c.g * amb.g, c.b * amb.b }; }
C TC(C c)       { return { c.r * amb.r, c.g * amb.g, c.b * amb.b }; }
void setc(C c, float a = 1.0f) { glColor4f(c.r, c.g, c.b, a); }

// ---------------------------------------------------------------- primitives
void rect(float x, float y, float w, float h) {
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}
void tri(float x1, float y1, float x2, float y2, float x3, float y3) {
    glBegin(GL_TRIANGLES); glVertex2f(x1, y1); glVertex2f(x2, y2); glVertex2f(x3, y3); glEnd();
}
void ellipse(float cx, float cy, float rx, float ry, int n = 28) {
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(cx, cy);
    for (int i = 0; i <= n; i++) {
        float a = 2 * PI * i / n;
        glVertex2f(cx + cosf(a) * rx, cy + sinf(a) * ry);
    }
    glEnd();
}
void circle(float cx, float cy, float r, int n = 28) { ellipse(cx, cy, r, r, n); }

// soft additive glow (bright centre fading to transparent edge)
void glow(float cx, float cy, float r, C c, float a) {
    if (a < 0.01f) return;
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(c.r, c.g, c.b, a); glVertex2f(cx, cy);
    glColor4f(c.r, c.g, c.b, 0);
    for (int i = 0; i <= 36; i++) {
        float ang = 2 * PI * i / 36;
        glVertex2f(cx + cosf(ang) * r, cy + sinf(ang) * r);
    }
    glEnd();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

// ---------------------------------------------------------------- terrain shape functions
float f0(float)        { return 0; }
float fHorizon(float)  { return HORIZON; }
float yTopE(float x)   { return 238 + 14 * sinf(x * 0.008f + 1) + 6 * sinf(x * 0.021f); }  // far river bank
float yBotE(float x)   { return 112 + 14 * sinf(x * 0.010f + 2) + 6 * sinf(x * 0.017f + 1); } // near river bank
float eB(float x)      { return yBotE(x) - 4; }
float eT(float x)      { return yTopE(x) + 4; }
float hillFar(float x) { return HORIZON + 42 + 25 * sinf(x * 0.006f + 1) + 14 * sinf(x * 0.015f); }
float hillNear(float x){ return HORIZON + 18 + 18 * sinf(x * 0.009f + 3) + 9 * sinf(x * 0.020f); }
float hillBase(float)  { return HORIZON - 6; }

// filled band between two curves with a colour gradient
void strip(float (*lo)(float), float (*hi)(float), C cl, C ch, float a = 1.0f) {
    glBegin(GL_QUAD_STRIP);
    for (float x = 0; x <= W + 8; x += 8) {
        setc(cl, a); glVertex2f(x, lo(x));
        setc(ch, a); glVertex2f(x, hi(x));
    }
    glEnd();
}

// ---------------------------------------------------------------- scene data
struct House  { float x, y, s; int type; bool smoke; };
struct TreeO  { float x, y, s; int type; float ph; };      // type 0 = round tree, 1 = palm
struct Boat   { float x, off, sp, s, dir, ph; int type; };
struct Bird   { float x, y, sp, s, ph, by; };
struct Fly    { float x, y, ph, sp; };
struct Tuft   { float x, y, s; };
struct Star   { float x, y, p; };
struct Cloud  { float x, y, s, v; };

vector<House> midHouses, fgHouses;
vector<TreeO> midTrees, fgTrees;
vector<Boat>  boats;
vector<Bird>  birds;
vector<Fly>   flies;
vector<Tuft>  tufts;
vector<Star>  stars;
vector<Cloud> clouds;

bool byFar(const House &a, const House &b) { return a.y > b.y; }
bool byFarT(const TreeO &a, const TreeO &b) { return a.y > b.y; }

void initScene() {
    srand(11);
    float hx[7] = {110, 300, 470, 640, 830, 1010, 1130};
    for (int i = 0; i < 7; i++)
        midHouses.push_back({hx[i], yTopE(hx[i]) + 22 + frand() * 20, 0.55f + frand() * 0.2f, i % 2, i % 3 == 0});
    float tx[9] = {40, 210, 390, 560, 740, 930, 1070, 1170, 700};
    for (int i = 0; i < 9; i++)
        midTrees.push_back({tx[i], yTopE(tx[i]) + 16 + frand() * 30, 0.5f + frand() * 0.25f, frand() < 0.5f ? 1 : 0, frand() * 6});
    sort(midHouses.begin(), midHouses.end(), byFar);
    sort(midTrees.begin(), midTrees.end(), byFarT);

    fgHouses.push_back({170, 38, 1.1f, 0, true});
    fgHouses.push_back({790, 34, 1.25f, 1, false});
    fgTrees.push_back({60, 40, 1.3f, 1, 1.0f});
    fgTrees.push_back({360, 30, 1.0f, 0, 2.0f});
    fgTrees.push_back({520, 50, 1.5f, 1, 4.0f});
    fgTrees.push_back({960, 35, 1.2f, 0, 3.0f});
    fgTrees.push_back({1110, 45, 1.4f, 1, 5.0f});
    fgTrees.push_back({650, 22, 0.9f, 0, 0.5f});

    boats.push_back({200, 0.55f, 38, 1.0f, 1, 0.0f, 0});
    boats.push_back({800, 0.30f, 26, 0.8f, -1, 2.0f, 1});
    boats.push_back({1000, 0.70f, 30, 1.1f, -1, 4.0f, 0});

    for (int i = 0; i < 9; i++)
        birds.push_back({-60.f - i * 38, 540.f + (i % 2 ? 1 : -1) * (i * 6), 55.f + frand() * 6, 9.f + frand() * 3, frand() * 6, 540.f + (i % 2 ? 1 : -1) * (i * 6)});
    for (int i = 0; i < 30; i++)
        flies.push_back({frand() * W, 30 + frand() * 280, frand() * 6, 0.5f + frand()});
    for (int i = 0; i < 90; i++) {
        float x = frand() * W;
        tufts.push_back({x, 6 + frand() * (yBotE(x) - 18), 5 + frand() * 5});
    }
    for (int i = 0; i < 80; i++)
        stars.push_back({frand() * W, HORIZON + 30 + frand() * (H - HORIZON - 30), frand() * 6});
    for (int i = 0; i < 5; i++)
        clouds.push_back({frand() * W, H * (0.68f + frand() * 0.25f), 0.8f + frand() * 0.7f, 8 + frand() * 10});
}

// ---------------------------------------------------------------- update
void update(float dt) {
    gT += dt;
    if (mode == 4) tod += dt / 50.0f;                                // full day = 50 seconds
    else {
        float d = fmodf(targetTod - tod + 1.5f, 1.0f) - 0.5f;        // shortest way to the chosen time
        tod += d * min(1.0f, dt * 2.0f);
    }
    tod = fmodf(tod + 1.0f, 1.0f);
    updateSkyState();

    for (auto &c : clouds) { c.x += c.v * dt; if (c.x > W + 150) c.x = -150; }
    for (auto &b : boats) {
        b.x += b.dir * b.sp * dt;
        if (b.dir > 0 && b.x > W + 80) b.x = -80;
        if (b.dir < 0 && b.x < -80)    b.x = W + 80;
    }
    for (auto &b : birds) {
        b.x += b.sp * dt;
        b.y = b.by + sinf(gT * 1.2f + b.ph) * 8;
        if (b.x > W + 60) b.x = -60;
    }
    for (auto &f : flies) {
        f.x += sinf(gT * f.sp + f.ph) * 12 * dt;
        f.y += cosf(gT * f.sp * 1.3f + f.ph) * 10 * dt;
    }
}

// ---------------------------------------------------------------- drawing: sky
C skyAt(float y) { return mixc(skyBot, skyTop, clamp01((y - HORIZON) / (H - HORIZON))); }

void reflect(float sx, float al, C c) {           // shimmering reflection of sun / moon on the river
    if (al < 0.01f) return;
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    float yb = yBotE(sx), yt = yTopE(sx);
    for (int i = 0; i < 16; i++) {
        float u = i / 15.f;
        float y = yb + (yt - yb) * (0.05f + 0.9f * u);
        float ox = sinf(gT * 3 + i * 1.3f) * 8;
        float w = (34 - u * 18) * (0.6f + 0.4f * sinf(gT * 4 + i));
        glColor4f(c.r, c.g, c.b, al * 0.5f * (1 - u * 0.5f));
        rect(sx + ox - w / 2, y - 1.5f, w, 3);
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

float sunX = -999, sunY = 0, sunA = 0, moonX = -999, moonA = 0;
C sunCol;

void drawSky() {
    glBegin(GL_QUADS);
    setc(skyBot); glVertex2f(0, HORIZON - 10); glVertex2f(W, HORIZON - 10);
    setc(skyTop); glVertex2f(W, H);            glVertex2f(0, H);
    glEnd();

    // stars
    glPointSize(2.0f);
    glBegin(GL_POINTS);
    for (auto &s : stars) {
        float a = dark * (0.4f + 0.6f * fabsf(sinf(gT * 1.3f + s.p)));
        glColor4f(1, 1, 1, a);
        glVertex2f(s.x, s.y);
    }
    glEnd();

    sunA = 0; moonA = 0;
    if (tod < 0.5f) {                                          // sun rises in the left, sets in the right
        float a = PI * (tod / 0.5f);
        sunX = W / 2.0f - cosf(a) * 520;
        sunY = HORIZON + sinf(a) * 330;
        sunCol = mixc(hexc(0xfff2a0), hexc(0xff7a30), 1 - sinf(a));
        glow(sunX, sunY, 170 + (1 - sinf(a)) * 90, sunCol, 0.55f);
        setc(sunCol); circle(sunX, sunY, 38);
        sunA = clamp01(sinf(a) * 3);
    } else {                                                   // moon
        float a = PI * ((tod - 0.5f) / 0.5f);
        moonX = W / 2.0f - cosf(a) * 520;
        float my = HORIZON + sinf(a) * 330;
        glow(moonX, my, 110, hexc(0xfff3c4), 0.35f);
        setc(hexc(0xfff3c4)); circle(moonX, my, 30);
        setc(skyAt(my));      circle(moonX + 15, my + 5, 27);  // cut-out gives a crescent
        moonA = clamp01(sinf(a) * 3);
    }

    // clouds
    for (auto &c : clouds) {
        setc(T(0xffffff), 0.9f - dark * 0.45f);
        circle(c.x,             c.y,            24 * c.s);
        circle(c.x + 28 * c.s,  c.y + 9 * c.s,  30 * c.s);
        circle(c.x + 60 * c.s,  c.y,            24 * c.s);
        circle(c.x + 30 * c.s,  c.y - 7 * c.s,  26 * c.s);
    }
}

// ---------------------------------------------------------------- drawing: land
void drawHills() {
    strip(hillBase, hillFar,  mixc(T(0x5f9a7a), skyBot, 0.35f), mixc(T(0x6fae8a), skyBot, 0.35f));
    strip(hillBase, hillNear, T(0x3f8f4a), T(0x58a85a));
}

void drawHouse(const House &h) {
    float x = h.x, y = h.y, s = h.s;
    setc(h.type ? T(0xe8c391) : T(0xd9a066)); rect(x - 30 * s, y, 60 * s, 34 * s);           // walls
    setc(T(0xb47a44)); rect(x - 30 * s, y, 60 * s, 4 * s);                                  // base strip
    if (h.type == 0) {                                                                      // thatched roof
        setc(T(0xd9b44a));
        glBegin(GL_QUADS);
        glVertex2f(x - 40 * s, y + 32 * s); glVertex2f(x + 40 * s, y + 32 * s);
        glVertex2f(x + 22 * s, y + 60 * s); glVertex2f(x - 22 * s, y + 60 * s);
        glEnd();
        setc(T(0xb8922e)); glLineWidth(1.5f);
        glBegin(GL_LINES);
        for (int i = -3; i <= 3; i++) { glVertex2f(x + i * 9 * s, y + 33 * s); glVertex2f(x + i * 5 * s, y + 59 * s); }
        glEnd();
    } else {                                                                                // red tile roof
        setc(T(0xc0483a)); tri(x - 40 * s, y + 32 * s, x + 40 * s, y + 32 * s, x, y + 62 * s);
        setc(T(0x8e3228)); rect(x - 40 * s, y + 30 * s, 80 * s, 3 * s);
    }
    setc(T(0x5a3a1e)); rect(x - 6 * s, y, 12 * s, 20 * s);                                  // door
    C glass = mixc(T(0x8fb6c9), hexc(0xffd66b), clamp01(dark * 1.3f));                      // window (lit at night)
    setc(glass); rect(x + 14 * s, y + 14 * s, 10 * s, 10 * s);
    setc(T(0x5a3a1e)); rect(x + 18.5f * s, y + 14 * s, 1 * s, 10 * s);
    glow(x + 19 * s, y + 19 * s, 34 * s, hexc(0xffc860), 0.55f * dark);
    glow(x, y + 8 * s, 40 * s, hexc(0xffc860), 0.25f * dark);

    if (h.smoke) {                                                                          // chimney smoke
        setc(T(0x7a5a3a)); rect(x - 22 * s, y + 50 * s, 6 * s, 14 * s);
        for (int i = 0; i < 6; i++) {
            float p = fmodf(gT * 0.3f + i / 6.0f, 1.0f);
            setc(T(0xdddddd), (1 - p) * 0.5f);
            circle(x - 19 * s + sinf(p * 6 + i) * 6 * s + p * 14 * s, y + 66 * s + p * 55 * s, (3 + p * 8) * s);
        }
    }
}

void drawRoundTree(const TreeO &o) {
    float s = o.s, sw = sinf(gT * 1.2f + o.ph) * 3 * s;
    setc(T(0x6b4a2a)); rect(o.x - 2.5f * s, o.y, 5 * s, 24 * s);
    float cx = o.x + sw, cy = o.y + 32 * s;
    setc(T(0x2f9e4f));
    circle(cx, cy, 18 * s); circle(cx - 14 * s, cy - 6 * s, 13 * s); circle(cx + 14 * s, cy - 6 * s, 13 * s);
    setc(T(0x4cc46a));
    circle(cx - 5 * s, cy + 6 * s, 9 * s); circle(cx + 9 * s, cy + 2 * s, 7 * s);
}

void drawPalm(const TreeO &o) {
    float s = o.s, sw = sinf(gT * 1.1f + o.ph) * 3 * s;
    float lean = 18 * s * (o.ph > 3 ? -1 : 1);
    setc(T(0x7a5a3a));
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= 10; i++) {
        float u = i / 10.f;
        float cx = o.x + lean * u * u + sw * u, cy = o.y + u * 85 * s, w = (4.5f - 1.5f * u) * s;
        glVertex2f(cx - w, cy); glVertex2f(cx + w, cy);
    }
    glEnd();
    float tx = o.x + lean + sw, ty = o.y + 85 * s;
    setc(T(0x2a8a3a));
    for (int k = 0; k < 7; k++) {                                       // fronds
        float a = PI * (0.05f + 0.9f * k / 6.f) + sinf(gT * 1.5f + k + o.ph) * 0.05f;
        float L = 36 * s;
        float mx = tx + cosf(a) * L * 0.55f, my = ty + sinf(a) * L * 0.55f + 4 * s;
        float ex = tx + cosf(a) * L,          ey = ty + sinf(a) * L - 10 * s * fabsf(cosf(a));
        float px = -sinf(a) * 5 * s, py = cosf(a) * 5 * s;
        glBegin(GL_QUADS);
        glVertex2f(tx, ty); glVertex2f(mx + px, my + py); glVertex2f(ex, ey); glVertex2f(mx - px, my - py);
        glEnd();
    }
    setc(T(0x5a3a1a)); circle(tx - 3 * s, ty - 4 * s, 3 * s); circle(tx + 3 * s, ty - 5 * s, 3 * s);  // coconuts
}

void drawTree(const TreeO &o) { if (o.type) drawPalm(o); else drawRoundTree(o); }

void drawTuft(const Tuft &t) {
    setc(T(0x2a7a30));
    float sw = sinf(gT * 2 + t.x) * 1.5f;
    tri(t.x - t.s * 0.4f, t.y, t.x - t.s * 0.1f, t.y, t.x - t.s * 0.5f + sw, t.y + t.s * 1.6f);
    tri(t.x - t.s * 0.2f, t.y, t.x + t.s * 0.2f, t.y, t.x + sw, t.y + t.s * 2.0f);
    tri(t.x + t.s * 0.1f, t.y, t.x + t.s * 0.4f, t.y, t.x + t.s * 0.5f + sw, t.y + t.s * 1.5f);
}

void drawGroundAndRiver() {
    strip(yTopE, fHorizon, T(0x4f9d3f), T(0x8dcc5e));          // far field
    strip(f0, yBotE, T(0x2f7f35), T(0x5fae48));                 // near bank
    strip(eB, yBotE, T(0x7a5a3a), T(0x8a6a44));                 // muddy edges
    strip(yTopE, eT, T(0x8a6a44), T(0x7a5a3a));

    strip(yBotE, yTopE, T(0x2c86c0), T(0x6cc3e8));              // water

    // sky reflection tint on water
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_QUAD_STRIP);
    for (float x = 0; x <= W + 8; x += 8) {
        glColor4f(skyBot.r, skyBot.g, skyBot.b, 0.0f);  glVertex2f(x, yBotE(x));
        glColor4f(skyBot.r, skyBot.g, skyBot.b, 0.22f); glVertex2f(x, yTopE(x));
    }
    glEnd();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // flowing ripples
    glLineWidth(2);
    glBegin(GL_LINES);
    for (int i = 0; i < 70; i++) {
        float sp = 14 + (i % 3) * 8;
        float x = fmodf(i * 97.3f + gT * sp, (float)W);
        float y = yBotE(x) + (yTopE(x) - yBotE(x)) * fmodf(i * 0.618f, 1.0f);
        setc(T(0xffffff), 0.35f);
        glVertex2f(x, y); glVertex2f(x + 12 + (i % 4) * 3, y);
    }
    glEnd();

    // sun / moon reflection
    if (sunA > 0)  reflect(sunX, sunA, sunCol);
    if (moonA > 0) reflect(moonX, moonA * 0.7f, hexc(0xfff3c4));
}

void drawBoat(const Boat &b) {
    float yy = yBotE(b.x) + (yTopE(b.x) - yBotE(b.x)) * b.off + sinf(gT * 2 + b.ph) * 2;
    float y2 = yBotE(b.x + 5) + (yTopE(b.x + 5) - yBotE(b.x + 5)) * b.off;
    float y1 = yBotE(b.x - 5) + (yTopE(b.x - 5) - yBotE(b.x - 5)) * b.off;
    float ang = atanf((y2 - y1) / 10.0f) * 57.2958f * 0.8f + sinf(gT * 2 + b.ph) * 2;

    glPushMatrix();
    glTranslatef(b.x, yy, 0);
    glRotatef(ang, 0, 0, 1);
    glScalef(b.dir * b.s, b.s, 1);

    // wake behind the boat
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glLineWidth(2);
    glBegin(GL_LINES);
    for (int i = 0; i < 3; i++) {
        glColor4f(1, 1, 1, 0.3f - i * 0.08f);
        glVertex2f(-46 - i * 12, -5 - i); glVertex2f(-58 - i * 12, -5 - i);
    }
    glEnd();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // hull
    setc(T(0x7a4a22));
    glBegin(GL_QUADS);
    glVertex2f(-42, 8); glVertex2f(-34, -6); glVertex2f(32, -6); glVertex2f(44, 10);
    glEnd();
    setc(T(0xa8703a)); rect(-40, 5, 82, 3);
    setc(T(0x3a2410)); rect(-34, -6, 66, 2);

    if (b.type == 1) {                                                 // covered boat (chhoi)
        setc(T(0xd9b44a));
        glBegin(GL_QUADS);
        glVertex2f(-26, 8); glVertex2f(22, 8); glVertex2f(16, 30); glVertex2f(-20, 30);
        glEnd();
        setc(T(0x8a6a24)); rect(-26, 8, 3, 6); rect(19, 8, 3, 6);
    } else {                                                           // boatman
        setc(T(0xd04a3a)); rect(-3, 8, 6, 16);                         // shirt
        setc(T(0x3a2a1a)); rect(-3, 4, 6, 5);                          // lungi
        setc(T(0xf0c090)); circle(0, 28, 4.5f);                        // head
        setc(T(0xe3c25a)); tri(-9, 29, 9, 29, 0, 40);                  // straw hat
        float a = -0.9f + 0.3f * sinf(gT * 2 + b.ph);                  // rowing oar
        setc(T(0x5a3a1a)); glLineWidth(2.5f);
        glBegin(GL_LINES);
        glVertex2f(3, 16); glVertex2f(3 + cosf(a) * 34, 16 + sinf(a) * 34);
        glEnd();
    }
    // lantern at night
    setc(hexc(0xffd66b)); circle(42, 14, 2.5f, 12);
    glow(42, 14, 46, hexc(0xffc860), 0.75f * dark);
    glPopMatrix();
}

void drawBird(const Bird &b) {
    float w = sinf(gT * 9 + b.ph) * b.s * 0.7f;
    setc(T(0x22222f), 0.9f);
    glLineWidth(2);
    glBegin(GL_LINE_STRIP);
    glVertex2f(b.x - b.s, b.y + w); glVertex2f(b.x, b.y); glVertex2f(b.x + b.s, b.y + w);
    glEnd();
}

void drawFireflies() {
    if (dark < 0.3f) return;
    for (auto &f : flies) {
        float a = dark * (0.4f + 0.6f * sinf(gT * 3 + f.ph));
        if (a > 0.05f) glow(f.x, f.y, 7, hexc(0xd8ff6a), a);
    }
}

void drawText(float x, float y, const char *s) {
    glColor4f(1, 1, 1, 0.9f);
    glRasterPos2f(x, y);
    for (; *s; s++) glutBitmapCharacter(GLUT_BITMAP_HELVETICA_12, *s);
}

// ---------------------------------------------------------------- glut callbacks
void display() {
    glClear(GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    drawSky();
    drawHills();
    drawGroundAndRiver();
    for (auto &h : midHouses) drawHouse(h);
    for (auto &t : midTrees)  drawTree(t);
    for (auto &t : tufts)     drawTuft(t);
    for (auto &b : boats)     drawBoat(b);
    for (auto &h : fgHouses)  drawHouse(h);
    for (auto &t : fgTrees)   drawTree(t);
    for (auto &b : birds)     drawBird(b);
    drawFireflies();

    drawText(12, H - 20, "A: Auto   1: Sunrise   2: Day   3: Sunset   4: Night   Right-click: Menu   ESC: Exit");
    glLineWidth(1);
    glutSwapBuffers();
}

void reshape(int w, int h) {
    float sc = min(w / (float)W, h / (float)H);               // keep scene aspect ratio
    int vw = (int)(W * sc), vh = (int)(H * sc);
    glViewport((w - vw) / 2, (h - vh) / 2, vw, vh);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluOrtho2D(0, W, 0, H);
    glMatrixMode(GL_MODELVIEW);
}

int lastT = 0;
void tick(int) {
    int t = glutGet(GLUT_ELAPSED_TIME);
    float dt = min(0.05f, (t - lastT) / 1000.0f);
    lastT = t;
    update(dt);
    glutPostRedisplay();
    glutTimerFunc(16, tick, 0);
}

void setMode(int m) {
    mode = m;
    if (m == 0) targetTod = 0.04f;    // sunrise
    if (m == 1) targetTod = 0.25f;    // day
    if (m == 2) targetTod = 0.46f;    // sunset
    if (m == 3) targetTod = 0.75f;    // night
}

void keyboard(unsigned char k, int, int) {
    switch (k) {
        case 'a': case 'A': setMode(4); break;
        case '1': setMode(0); break;
        case '2': setMode(1); break;
        case '3': setMode(2); break;
        case '4': setMode(3); break;
        case 27: glutLeaveMainLoop(); break;
    }
}

void menu(int id) {
    if (id == 5) glutLeaveMainLoop(); else setMode(id);
}

int main(int argc, char **argv) {
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA);
    glutInitWindowSize(1200, 700);
    glutCreateWindow("Village Scenery Animation");

    glClearColor(0, 0, 0, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    initScene();
    updateSkyState();

    glutDisplayFunc(display);
    glutReshapeFunc(reshape);
    glutKeyboardFunc(keyboard);

    glutCreateMenu(menu);
    glutAddMenuEntry("Auto cycle", 4);
    glutAddMenuEntry("Sunrise", 0);
    glutAddMenuEntry("Day", 1);
    glutAddMenuEntry("Sunset", 2);
    glutAddMenuEntry("Night", 3);
    glutAddMenuEntry("Exit", 5);
    glutAttachMenu(GLUT_RIGHT_BUTTON);

    lastT = glutGet(GLUT_ELAPSED_TIME);
    glutTimerFunc(16, tick, 0);
    glutMainLoop();
    return 0;
}
