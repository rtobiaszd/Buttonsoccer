// Renderizacao OpenGL ES 3: malhas unitarias, sombreamento por pixel
// (luz principal + preenchimento + ambiente hemisferico + 2 luzes pontuais
// com queda, especular Blinn-Phong por material e microtextura procedural
// barata por hash/ruido no fragmento) e texto 3x5 como quads.
// Sem shadow map (custo no Quest): sombra de contato radial com gradiente
// + deslocamento coerente com a direcao da luz principal (ver shadow()).
#pragma once
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/log.h>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "FutBotaoVR", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "FutBotaoVR", __VA_ARGS__)

struct Vec3 { float x = 0, y = 0, z = 0; };
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(Vec3 a) { float l = length(a); return l > 0 ? a * (1.0f / l) : a; }

struct Mat4 { float m[16]; };  // column-major
inline Mat4 matIdentity() {
  Mat4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f; return r;
}
inline Mat4 matMul(const Mat4& a, const Mat4& b) {
  Mat4 r{};
  for (int c = 0; c < 4; c++)
    for (int row = 0; row < 4; row++) {
      float s = 0;
      for (int k = 0; k < 4; k++) s += a.m[k * 4 + row] * b.m[c * 4 + k];
      r.m[c * 4 + row] = s;
    }
  return r;
}
// Modelo: translacao + rotacao Y + escala (suficiente para mesa/botoes/painel).
inline Mat4 matCompose(Vec3 pos, float rotY, Vec3 scale) {
  float c = std::cos(rotY), s = std::sin(rotY);
  Mat4 r = matIdentity();
  r.m[0] = c * scale.x;  r.m[2] = -s * scale.x;
  r.m[5] = scale.y;
  r.m[8] = s * scale.z;  r.m[10] = c * scale.z;
  r.m[12] = pos.x; r.m[13] = pos.y; r.m[14] = pos.z;
  return r;
}
// Feixe (caixa fina) entre dois pontos, eixo Y alinhado a direcao.
inline Mat4 matBeam(Vec3 a, Vec3 b, float thickness) {
  Vec3 dir = b - a;
  float len = length(dir);
  if (len < 1e-6f) return matCompose(a, 0, {thickness, thickness, thickness});
  Vec3 y = dir * (1.0f / len);
  Vec3 ref = std::fabs(y.y) > 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
  Vec3 x = normalize(cross(ref, y));
  Vec3 z = cross(x, y);
  Mat4 r = matIdentity();
  r.m[0] = x.x * thickness; r.m[1] = x.y * thickness; r.m[2] = x.z * thickness;
  r.m[4] = y.x * len;       r.m[5] = y.y * len;       r.m[6] = y.z * len;
  r.m[8] = z.x * thickness; r.m[9] = z.y * thickness; r.m[10] = z.z * thickness;
  Vec3 mid = (a + b) * 0.5f;
  r.m[12] = mid.x; r.m[13] = mid.y; r.m[14] = mid.z;
  return r;
}

struct Color { float r, g, b; };

// Material fisico simples (API do Renderer via setMaterial/drawModel).
// pattern: 0 nenhum, 1 grama, 2 madeira (veio), 3 tecido (trama),
// 4 metal escovado, 5 sombra radial (alpha em gradiente), 6 pedra/asfalto,
// 7 pele (ruido sutil). noiseScale = frequencia em 1/m no espaco de mundo.
struct Material {
  float roughness = 0.55f;   // 0 espelhado .. 1 fosco
  float specular = 0.25f;    // intensidade do brilho especular
  float noiseScale = 0.0f;
  float noiseAmount = 0.0f;  // 0..~0.5 variacao procedural da cor
  float emissive = 0.0f;     // fracao da cor emitida (neon, lampadas)
  float pattern = 0.0f;
};
inline constexpr Material kMatDefault{};
inline constexpr Material kMatPlastic{0.22f, 0.85f, 260.0f, 0.05f, 0.0f, 0.0f};
inline constexpr Material kMatFabric{0.92f, 0.04f, 420.0f, 0.10f, 0.0f, 3.0f};
inline constexpr Material kMatSkin{0.62f, 0.14f, 300.0f, 0.06f, 0.0f, 7.0f};
inline constexpr Material kMatHair{0.85f, 0.08f, 500.0f, 0.12f, 0.0f, 3.0f};
inline constexpr Material kMatGrassWet{0.34f, 0.62f, 190.0f, 0.34f, 0.0f, 1.0f};
inline constexpr Material kMatWood{0.48f, 0.38f, 26.0f, 0.30f, 0.0f, 2.0f};
inline constexpr Material kMatMetal{0.28f, 0.95f, 600.0f, 0.06f, 0.0f, 4.0f};
inline constexpr Material kMatPaint{0.38f, 0.45f, 320.0f, 0.05f, 0.0f, 0.0f};
inline constexpr Material kMatMatte{0.90f, 0.05f, 200.0f, 0.05f, 0.0f, 6.0f};
inline constexpr Material kMatEmissive{0.60f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
inline constexpr Material kMatShadow{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 5.0f};
inline constexpr Material kMatModel{0.72f, 0.18f, 60.0f, 0.05f, 0.0f, 6.0f};

// Iluminacao da cena (por arena / realidade aumentada).
struct Lighting {
  Vec3 keyDir{0.35f, 0.85f, 0.40f};       // direcao PARA a luz principal
  Color keyColor{0.92f, 0.90f, 0.84f};
  Vec3 fillDir{-0.55f, 0.35f, -0.45f};    // preenchimento frio oposto
  Color fillColor{0.20f, 0.24f, 0.32f};
  Color skyColor{0.30f, 0.36f, 0.48f};    // hemisferio: ceu
  Color groundColor{0.16f, 0.20f, 0.14f}; // hemisferio: chao/grama
  Vec3 pointPos[2] = {{-2.9f, 2.9f, -3.1f}, {2.9f, 2.9f, -3.1f}};
  Color pointColor[2] = {{0.55f, 0.52f, 0.42f}, {0.55f, 0.52f, 0.42f}};
};

struct Mesh {
  GLuint vbo = 0, ibo = 0;
  int indexCount = 0;
};

// Modelo 3D externo (.mesh, ver tools/convert-models.py): malha texturizada
// CC0 carregada dos assets do APK. loaded=false => usar visual procedural.
struct ModelMesh {
  GLuint vbo = 0, ibo = 0, tex = 0;
  int indexCount = 0;
  bool loaded = false;
};

class Renderer {
 public:
  struct Loc {
    GLint model = -1, viewProj = -1, color = -1, gamma = -1, alpha = -1,
          tex = -1, eyePos = -1, mat = -1, mat2 = -1, keyDir = -1,
          keyColor = -1, fillDir = -1, fillColor = -1, skyColor = -1,
          groundColor = -1, pointPos = -1, pointColor = -1;
  };
  static void cacheLocations(GLuint prog, Loc& l) {
    auto get = [&](const char* n) { return glGetUniformLocation(prog, n); };
    l.model = get("uModel"); l.viewProj = get("uViewProj");
    l.color = get("uColor"); if (l.color < 0) l.color = get("uTint");
    l.gamma = get("uGamma"); l.alpha = get("uAlpha"); l.tex = get("uTex");
    l.eyePos = get("uEyePos"); l.mat = get("uMat"); l.mat2 = get("uMat2");
    l.keyDir = get("uKeyDir"); l.keyColor = get("uKeyColor");
    l.fillDir = get("uFillDir"); l.fillColor = get("uFillColor");
    l.skyColor = get("uSkyColor"); l.groundColor = get("uGroundColor");
    l.pointPos = get("uPointPos"); l.pointColor = get("uPointColor");
  }
  bool init() {
    // Fragmento comum: por pixel, com posicao de mundo/local.
    const char* kShade =
        "uniform vec3 uEyePos; uniform vec4 uMat; uniform vec2 uMat2;\n"
        "uniform vec3 uKeyDir; uniform vec3 uKeyColor;\n"
        "uniform vec3 uFillDir; uniform vec3 uFillColor;\n"
        "uniform vec3 uSkyColor; uniform vec3 uGroundColor;\n"
        "uniform vec3 uPointPos[2]; uniform vec3 uPointColor[2];\n"
        "float hash12(vec2 p){ vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
        "  p3 += dot(p3, p3.yzx + 33.33); return fract((p3.x + p3.y) * p3.z); }\n"
        "float vnoise(vec2 p){ vec2 i = floor(p), f = fract(p);\n"
        "  f = f * f * (3.0 - 2.0 * f);\n"
        "  return mix(mix(hash12(i), hash12(i + vec2(1,0)), f.x),\n"
        "             mix(hash12(i + vec2(0,1)), hash12(i + vec2(1,1)), f.x), f.y); }\n"
        "vec3 shade(vec3 base, vec3 nIn, vec3 wpos, vec3 lpos, inout float alpha){\n"
        "  vec3 n = normalize(nIn);\n"
        "  float rough = clamp(uMat.x, 0.03, 1.0);\n"
        "  float pattern = uMat2.y;\n"
        "  if (pattern > 4.5 && pattern < 5.5) {  // sombra de contato radial\n"
        "    float rr = length(lpos.xz);\n"
        "    alpha *= pow(clamp(1.0 - rr, 0.0, 1.0), 1.7);\n"
        "    return base; }\n"
        "  float amt = uMat.w; float scale = max(uMat.z, 1.0);\n"
        "  if (amt > 0.001) {\n"
        "    float f = 0.0;\n"
        "    if (pattern > 0.5 && pattern < 1.5) {          // grama: fios+manchas\n"
        "      float blade = hash12(floor(wpos.xz * scale));\n"
        "      float patch = vnoise(wpos.xz * 9.0);\n"
        "      float mow = 0.5 + 0.5 * sin(wpos.z * 23.6);\n"
        "      f = (blade - 0.5) * 0.9 + (patch - 0.5) * 0.7 + (mow - 0.5) * 0.18;\n"
        "      n = normalize(n + vec3(blade - 0.5, 0.0, patch - 0.5) * 0.38);\n"
        "    } else if (pattern > 1.5 && pattern < 2.5) {   // madeira: veio\n"
        "      float warp = vnoise(wpos.xz * 7.0) * 2.6 + vnoise(wpos.zy * 11.0);\n"
        "      float grain = sin((wpos.x * scale + warp) * 6.2831);\n"
        "      float pore = hash12(floor(vec2(wpos.x * 700.0, wpos.z * 90.0)));\n"
        "      f = grain * 0.55 + (pore - 0.5) * 0.35;\n"
        "    } else if (pattern > 2.5 && pattern < 3.5) {   // tecido: trama\n"
        "      float weave = sin(wpos.x * scale) * sin((wpos.y + wpos.z) * scale);\n"
        "      f = weave * 0.6 + (vnoise(wpos.xz * 60.0) - 0.5) * 0.4;\n"
        "    } else if (pattern > 3.5 && pattern < 4.5) {   // metal escovado\n"
        "      f = sin(wpos.y * scale + vnoise(wpos.xz * 40.0) * 4.0) * 0.5;\n"
        "    } else if (pattern > 5.5 && pattern < 6.5) {   // pedra/asfalto\n"
        "      f = (vnoise(wpos.xz * scale * 0.35) - 0.5) * 1.1\n"
        "        + (hash12(floor(wpos.xz * scale)) - 0.5) * 0.6;\n"
        "    } else {                                       // generico/pele\n"
        "      f = (vnoise(wpos.xz * scale * 0.22 + wpos.y * 13.0) - 0.5) * 1.2\n"
        "        + (hash12(floor(wpos.xz * scale)) - 0.5) * 0.35;\n"
        "    }\n"
        "    base *= clamp(1.0 + f * amt, 0.55, 1.45);\n"
        "  }\n"
        "  vec3 v = normalize(uEyePos - wpos);\n"
        "  if (dot(n, v) < 0.0) n = -n;  // faces internas de caixas finas\n"
        "  vec3 hemi = mix(uGroundColor, uSkyColor, n.y * 0.5 + 0.5);\n"
        "  float shin = mix(160.0, 7.0, rough * rough);\n"
        "  float fres = 0.04 + 0.96 * pow(clamp(1.0 - max(dot(n, v), 0.0), 0.0, 1.0), 5.0);\n"
        "  vec3 light = hemi;\n"
        "  vec3 spec = vec3(0.0);\n"
        "  for (int i = 0; i < 2; i++) {  // principal (i=0) + preenchimento\n"
        "    vec3 ld = i == 0 ? normalize(uKeyDir) : normalize(uFillDir);\n"
        "    vec3 lc = i == 0 ? uKeyColor : uFillColor;\n"
        "    float wrap = clamp((dot(n, ld) + 0.22) / 1.22, 0.0, 1.0);\n"
        "    light += lc * wrap;\n"
        "    vec3 h = normalize(ld + v);\n"
        "    spec += lc * pow(max(dot(n, h), 0.0), shin) * uMat.y\n"
        "            * (0.30 + 0.70 * fres) * wrap;\n"
        "  }\n"
        "  for (int i = 0; i < 2; i++) {  // refletores: queda com a distancia\n"
        "    vec3 toL = uPointPos[i] - wpos;\n"
        "    float d = length(toL); vec3 ld = toL / max(d, 0.001);\n"
        "    float atten = 1.0 / (1.0 + 0.16 * d * d);\n"
        "    float diff = max(dot(n, ld), 0.0);\n"
        "    light += uPointColor[i] * diff * atten;\n"
        "    vec3 h = normalize(ld + v);\n"
        "    spec += uPointColor[i] * pow(max(dot(n, h), 0.0), shin)\n"
        "            * uMat.y * (0.30 + 0.70 * fres) * atten;\n"
        "  }\n"
        "  vec3 c = base * light + spec + base * uMat2.x;\n"
        "  return min(c, vec3(1.25));\n"
        "}\n";
    std::string vs =
        "#version 300 es\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec3 aNormal;\n"
        "uniform mat4 uModel; uniform mat4 uViewProj;\n"
        "out vec3 vNormal; out vec3 vWorld; out vec3 vLocal;\n"
        "void main(){ vec4 w = uModel * vec4(aPos,1.0);\n"
        "  vWorld = w.xyz; vLocal = aPos;\n"
        "  vNormal = mat3(uModel) * aNormal;\n"
        "  gl_Position = uViewProj * w; }\n";
    std::string fs = std::string(
        "#version 300 es\nprecision highp float;\n"
        "in vec3 vNormal; in vec3 vWorld; in vec3 vLocal;\n"
        "uniform vec3 uColor; uniform float uGamma; uniform float uAlpha;\n"
        "out vec4 oColor;\n") + kShade +
        "void main(){ float a = uAlpha;\n"
        "  vec3 c = shade(uColor, vNormal, vWorld, vLocal, a);\n"
        "  oColor = vec4(pow(max(c, vec3(0.0)), vec3(uGamma)), a); }\n";
    program_ = makeProgram(vs.c_str(), fs.c_str());
    textProgram_ = makeProgram(
        "#version 300 es\n"
        "layout(location=0) in vec3 aPos;\n"
        "uniform mat4 uViewProj;\n"
        "void main(){ gl_Position = uViewProj * vec4(aPos,1.0); }\n",
        "#version 300 es\n"
        "precision mediump float;\n"
        "uniform vec3 uColor; uniform float uGamma; out vec4 oColor;\n"
        "void main(){ oColor = vec4(pow(uColor, vec3(uGamma)),1.0); }\n");
    std::string mvs =
        "#version 300 es\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec3 aNormal;\n"
        "layout(location=2) in vec2 aUv;\n"
        "uniform mat4 uModel; uniform mat4 uViewProj;\n"
        "out vec3 vNormal; out vec3 vWorld; out vec3 vLocal; out vec2 vUv;\n"
        "void main(){ vec4 w = uModel * vec4(aPos,1.0);\n"
        "  vWorld = w.xyz; vLocal = aPos; vUv = aUv;\n"
        "  vNormal = mat3(uModel) * aNormal;\n"
        "  gl_Position = uViewProj * w; }\n";
    std::string mfs = std::string(
        "#version 300 es\nprecision highp float;\n"
        "in vec3 vNormal; in vec3 vWorld; in vec3 vLocal; in vec2 vUv;\n"
        "uniform sampler2D uTex; uniform vec3 uTint; uniform float uGamma;\n"
        "out vec4 oColor;\n") + kShade +
        "void main(){ float a = 1.0;\n"
        "  vec3 base = texture(uTex, vUv).rgb * uTint;\n"
        "  vec3 c = shade(base, vNormal, vWorld, vLocal, a);\n"
        "  oColor = vec4(pow(max(c, vec3(0.0)), vec3(uGamma)), 1.0); }\n";
    modelProgram_ = makeProgram(mvs.c_str(), mfs.c_str());
    if (!program_ || !textProgram_ || !modelProgram_) return false;
    cacheLocations(program_, loc_);
    cacheLocations(modelProgram_, modelLoc_);
    // Malhas centrais mais densas/suaves; esfera leve p/ torcida/estrelas.
    box_ = makeBox();
    cyl_ = makeLathe({{0.0f,-0.5f},{0.40f,-0.5f},{0.485f,-0.44f},{0.5f,-0.34f},
                      {0.5f,0.34f},{0.485f,0.44f},{0.40f,0.5f},{0.0f,0.5f}}, 48);
    button_ = makeLathe({{0.0f,-0.5f},{0.60f,-0.5f},{0.84f,-0.465f},{0.955f,-0.34f},
                         {1.0f,-0.14f},{0.995f,0.04f},{0.945f,0.16f},{0.885f,0.22f},
                         {0.90f,0.30f},{0.82f,0.42f},{0.66f,0.495f},{0.0f,0.5f}}, 72);
    disc_ = makeLathe({{0.0f,-0.5f},{0.52f,-0.5f},{0.78f,-0.44f},{0.93f,-0.27f},
                       {1.0f,-0.06f},{1.0f,0.06f},{0.93f,0.27f},{0.78f,0.44f},
                       {0.52f,0.5f},{0.0f,0.5f}}, 64);
    sphere_ = makeSphere(28, 20);
    sphereLow_ = makeSphere(12, 8);
    ring_ = makeRing(72);
    glGenBuffers(1, &textVbo_);
    return true;
  }

  void setGamma(float g) { gamma_ = g; }
  void setEyePos(Vec3 eye) { eyePos_ = eye; }
  void setMaterial(const Material& m) { material_ = m; }
  const Material& material() const { return material_; }
  void setLighting(const Lighting& l) { lighting_ = l; }
  const Lighting& lighting() const { return lighting_; }
  void beginFrame(const Mat4& viewProj) {
    viewProj_ = viewProj;
    material_ = kMatDefault;  // material nao vaza entre camadas (mesa/HUD)
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_BLEND);
  }

  void applyShadeUniforms(const Loc& l, const Material& m) {
    glUniform3f(l.eyePos, eyePos_.x, eyePos_.y, eyePos_.z);
    glUniform4f(l.mat, m.roughness, m.specular, m.noiseScale, m.noiseAmount);
    glUniform2f(l.mat2, m.emissive, m.pattern);
    glUniform3f(l.keyDir, lighting_.keyDir.x, lighting_.keyDir.y, lighting_.keyDir.z);
    glUniform3f(l.keyColor, lighting_.keyColor.r, lighting_.keyColor.g, lighting_.keyColor.b);
    glUniform3f(l.fillDir, lighting_.fillDir.x, lighting_.fillDir.y, lighting_.fillDir.z);
    glUniform3f(l.fillColor, lighting_.fillColor.r, lighting_.fillColor.g, lighting_.fillColor.b);
    glUniform3f(l.skyColor, lighting_.skyColor.r, lighting_.skyColor.g, lighting_.skyColor.b);
    glUniform3f(l.groundColor, lighting_.groundColor.r, lighting_.groundColor.g, lighting_.groundColor.b);
    float pp[6] = {lighting_.pointPos[0].x, lighting_.pointPos[0].y, lighting_.pointPos[0].z,
                   lighting_.pointPos[1].x, lighting_.pointPos[1].y, lighting_.pointPos[1].z};
    float pc[6] = {lighting_.pointColor[0].r, lighting_.pointColor[0].g, lighting_.pointColor[0].b,
                   lighting_.pointColor[1].r, lighting_.pointColor[1].g, lighting_.pointColor[1].b};
    glUniform3fv(l.pointPos, 2, pp);
    glUniform3fv(l.pointColor, 2, pc);
  }

  void draw(const Mesh& mesh, const Mat4& model, Color color) {
    draw(mesh, model, color, material_);
  }
  void draw(const Mesh& mesh, const Mat4& model, Color color, const Material& m) {
    glUseProgram(program_);
    glUniformMatrix4fv(loc_.model, 1, GL_FALSE, model.m);
    glUniformMatrix4fv(loc_.viewProj, 1, GL_FALSE, viewProj_.m);
    glUniform3f(loc_.color, color.r, color.g, color.b);
    glUniform1f(loc_.gamma, gamma_);
    glUniform1f(loc_.alpha, alpha_);
    applyShadeUniforms(loc_, m);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void*)12);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ibo);
    glDrawElements(GL_TRIANGLES, mesh.indexCount, GL_UNSIGNED_SHORT, nullptr);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
  }

  void box(Vec3 pos, Vec3 scale, Color c, float rotY = 0) { draw(box_, matCompose(pos, rotY, scale), c); }
  void cyl(Vec3 pos, Vec3 scale, Color c) { draw(cyl_, matCompose(pos, 0, scale), c); }
  // Botao tronco-conico com bisel (perfil de torno), diametro/altura em metros.
  void button(Vec3 pos, float diameter, float height, Color c, float rotY = 0) {
    draw(button_, matCompose(pos, rotY, {diameter * 0.5f, height, diameter * 0.5f}), c);
  }
  // Disco achatado com bisel lateral (bola do futebol de botao).
  void disc(Vec3 pos, float diameter, float height, Color c, float rotY = 0) {
    draw(disc_, matCompose(pos, rotY, {diameter * 0.5f, height, diameter * 0.5f}), c);
  }
  void sphere(Vec3 pos, float diameter, Color c) { draw(sphere_, matCompose(pos, 0, {diameter, diameter, diameter}), c); }
  // Brilho eliptico suave (reflexo de refletor em superficie molhada):
  // mesmo gradiente radial da sombra, mas aditivo e colorido.
  void glowEllipse(Vec3 pos, float dx, float dz, Color c, float alpha) {
    Material saved = material_;
    beginAlpha(alpha, true);
    draw(disc_, matCompose(pos, 0, {dx * 0.5f, 0.004f, dz * 0.5f}), c,
         kMatShadow);
    endAlpha();
    material_ = saved;
  }
  // Esfera leve p/ multidao/estrelas (muitas instancias pequenas).
  void sphereLow(Vec3 pos, float diameter, Color c) { draw(sphereLow_, matCompose(pos, 0, {diameter, diameter, diameter}), c); }
  // Sombra de contato suave: disco eliptico com alpha radial em gradiente
  // (sem shadow map). Quem chama desloca o centro contra a luz principal.
  void shadow(Vec3 pos, float dx, float dz, float alpha, float rotY = 0) {
    Material saved = material_;
    beginAlpha(alpha, false);
    draw(disc_, matCompose(pos, rotY, {dx * 0.5f, 0.004f, dz * 0.5f}),
         {0.015f, 0.045f, 0.025f}, kMatShadow);
    endAlpha();
    material_ = saved;
  }
  void ring(Vec3 pos, float diameter, Color c) { draw(ring_, matCompose(pos, 0, {diameter, 1, diameter}), c); }
  void beam(Vec3 a, Vec3 b, float thickness, Color c) { draw(box_, matBeam(a, b, thickness), c); }
  void ellipsoid(Vec3 pos, Vec3 scale, Color c) { draw(sphere_, matCompose(pos, 0, scale), c); }
  // Variantes translucidas leves (feixes de luz, reflexos, rastros, chuva):
  // blend aditivo opcional, sem escrever profundidade. Sem pos-processo.
  // Translucidos sao emissivos (feixe/halo/reflexo nao apagam com a luz),
  // exceto quando o material atual ja e o de sombra/grama molhada.
  Material alphaMaterial() const {
    Material m = material_;
    if (m.pattern < 4.5f || m.pattern > 5.5f) {
      m.emissive = std::max(m.emissive, 0.9f);
      m.specular = 0.0f;
      m.noiseAmount = 0.0f;
    }
    return m;
  }
  void alphaBox(Vec3 pos, Vec3 scale, Color c, float alpha, bool additive = true, float rotY = 0) {
    Material saved = material_; material_ = alphaMaterial();
    beginAlpha(alpha, additive); box(pos, scale, c, rotY); endAlpha();
    material_ = saved;
  }
  void alphaDisc(Vec3 pos, float diameter, float height, Color c, float alpha, bool additive = true) {
    Material saved = material_; material_ = alphaMaterial();
    beginAlpha(alpha, additive); disc(pos, diameter, height, c); endAlpha();
    material_ = saved;
  }
  void alphaSphere(Vec3 pos, Vec3 scale, Color c, float alpha, bool additive = true) {
    Material saved = material_; material_ = alphaMaterial();
    beginAlpha(alpha, additive); ellipsoid(pos, scale, c); endAlpha();
    material_ = saved;
  }
  void alphaBeam(Vec3 a, Vec3 b, float thickness, Color c, float alpha, bool additive = true) {
    Material saved = material_; material_ = alphaMaterial();
    beginAlpha(alpha, additive); beam(a, b, thickness, c); endAlpha();
    material_ = saved;
  }

  void beginAlpha(float alpha, bool additive) {
    alpha_ = alpha;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
  }
  void endAlpha() {
    alpha_ = 1.0f;
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
  }

  // Texto plano voltado para +z, centrado em `center`. charH = altura da letra (m).
  void text(const std::string& s, Vec3 center, float charH, Color c) {
    float px = charH / 5.0f;
    float charW = px * 4.0f;
    float totalW = charW * (float)s.size() - px;
    float x0 = center.x - totalW * 0.5f;
    float y0 = center.y + charH * 0.5f;
    std::vector<float> verts;
    for (size_t i = 0; i < s.size(); i++) {
      const uint16_t* glyph = glyphFor(s[i]);
      if (!glyph) continue;
      for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++) {
          if (!((*glyph >> (14 - (row * 3 + col))) & 1)) continue;
          float x = x0 + i * charW + col * px;
          float y = y0 - (row + 1) * px;
          float z = center.z;
          float quad[18] = {x, y, z, x + px, y, z, x + px, y + px, z,
                            x, y, z, x + px, y + px, z, x, y + px, z};
          verts.insert(verts.end(), quad, quad + 18);
        }
    }
    if (verts.empty()) return;
    glUseProgram(textProgram_);
    glUniformMatrix4fv(glGetUniformLocation(textProgram_, "uViewProj"), 1, GL_FALSE, viewProj_.m);
    glUniform3f(glGetUniformLocation(textProgram_, "uColor"), c.r, c.g, c.b);
    glUniform1f(glGetUniformLocation(textProgram_, "uGamma"), gamma_);
    glBindBuffer(GL_ARRAY_BUFFER, textVbo_);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(verts.size() / 3));
    glDisableVertexAttribArray(0);
  }

  // Texto deitado no plano da mesa (numero do botao), rotY orienta a leitura.
  void textFlat(const std::string& s, Vec3 center, float charH, Color c, float rotY = 0) {
    float px = charH / 5.0f;
    float charW = px * 4.0f;
    float totalW = charW * (float)s.size() - px;
    float cs = std::cos(rotY), sn = std::sin(rotY);
    std::vector<float> verts;
    auto push = [&](float lx, float lz) {
      verts.insert(verts.end(), {center.x + lx * cs - lz * sn, center.y,
                                 center.z + lx * sn + lz * cs});
    };
    for (size_t i = 0; i < s.size(); i++) {
      const uint16_t* glyph = glyphFor(s[i]);
      if (!glyph) continue;
      for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++) {
          if (!((*glyph >> (14 - (row * 3 + col))) & 1)) continue;
          float x = -totalW * 0.5f + i * charW + col * px;
          float z = -charH * 0.5f + row * px;
          push(x, z); push(x + px, z); push(x + px, z + px);
          push(x, z); push(x + px, z + px); push(x, z + px);
        }
    }
    if (verts.empty()) return;
    glUseProgram(textProgram_);
    glUniformMatrix4fv(glGetUniformLocation(textProgram_, "uViewProj"), 1, GL_FALSE, viewProj_.m);
    glUniform3f(glGetUniformLocation(textProgram_, "uColor"), c.r, c.g, c.b);
    glUniform1f(glGetUniformLocation(textProgram_, "uGamma"), gamma_);
    glBindBuffer(GL_ARRAY_BUFFER, textVbo_);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(verts.size() / 3));
    glDisableVertexAttribArray(0);
  }

  // Carrega .mesh dos assets (AAssetManager). Falha => loaded=false e o
  // jogo segue com o visual procedural (fallback, sem cair).
  ModelMesh loadModel(AAssetManager* assets, const char* path) {
    ModelMesh m;
    if (!assets) return m;
    AAsset* a = AAssetManager_open(assets, path, AASSET_MODE_BUFFER);
    if (!a) { LOGE("modelo ausente: %s", path); return m; }
    size_t size = (size_t)AAsset_getLength(a);
    std::vector<uint8_t> data(size);
    bool ok = AAsset_read(a, data.data(), size) == (int)size;
    AAsset_close(a);
    if (!ok || size < 24 || std::memcmp(data.data(), "FBVM", 4) != 0) return m;
    auto u32 = [&](size_t off) {
      uint32_t v; std::memcpy(&v, data.data() + off, 4); return v;
    };
    uint32_t nVerts = u32(8), nIdx = u32(12), texW = u32(16), texH = u32(20);
    size_t need = 24 + (size_t)nVerts * 32 + (size_t)nIdx * 4 +
                  (size_t)texW * texH * 2;
    if (need > size || nVerts == 0 || nIdx == 0) return m;
    const uint8_t* verts = data.data() + 24;
    const uint8_t* idx = verts + (size_t)nVerts * 32;
    const uint8_t* tex = idx + (size_t)nIdx * 4;
    glGenBuffers(1, &m.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, (size_t)nVerts * 32, verts, GL_STATIC_DRAW);
    glGenBuffers(1, &m.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (size_t)nIdx * 4, idx, GL_STATIC_DRAW);
    glGenTextures(1, &m.tex);
    glBindTexture(GL_TEXTURE_2D, m.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB565, (GLsizei)texW, (GLsizei)texH, 0,
                 GL_RGB, GL_UNSIGNED_SHORT_5_6_5, tex);
    glGenerateMipmap(GL_TEXTURE_2D);
    m.indexCount = (int)nIdx;
    m.loaded = true;
    LOGI("modelo %s: %u tris", path, nIdx / 3);
    return m;
  }

  void drawModel(const ModelMesh& m, const Mat4& model,
                 Color tint = {1, 1, 1}, const Material& mat = kMatModel) {
    if (!m.loaded) return;
    glUseProgram(modelProgram_);
    glUniformMatrix4fv(modelLoc_.model, 1, GL_FALSE, model.m);
    glUniformMatrix4fv(modelLoc_.viewProj, 1, GL_FALSE, viewProj_.m);
    glUniform3f(modelLoc_.color, tint.r, tint.g, tint.b);
    glUniform1f(modelLoc_.gamma, gamma_);
    applyShadeUniforms(modelLoc_, mat);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m.tex);
    glUniform1i(modelLoc_.tex, 0);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 32, (void*)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, (void*)24);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    glDrawElements(GL_TRIANGLES, m.indexCount, GL_UNSIGNED_INT, nullptr);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
  }

 private:
  Loc loc_, modelLoc_;
  GLuint program_ = 0, textProgram_ = 0, modelProgram_ = 0, textVbo_ = 0;
  Mesh box_, cyl_, sphere_, sphereLow_, ring_, button_, disc_;
  Mat4 viewProj_ = matIdentity();
  float gamma_ = 1.0f;
  float alpha_ = 1.0f;
  Material material_ = kMatDefault;
  Lighting lighting_;
  Vec3 eyePos_{0, 1.6f, 0};

  static GLuint compile(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      char log[512]; glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
      LOGE("shader: %s", log);
      glDeleteShader(sh);
      return 0;
    }
    return sh;
  }
  static GLuint makeProgram(const char* vs, const char* fs) {
    GLuint v = compile(GL_VERTEX_SHADER, vs), f = compile(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { LOGE("link falhou"); return 0; }
    return p;
  }
  static Mesh upload(const std::vector<float>& verts, const std::vector<uint16_t>& idx) {
    Mesh m;
    glGenBuffers(1, &m.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &m.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size() * sizeof(uint16_t), idx.data(), GL_STATIC_DRAW);
    m.indexCount = (int)idx.size();
    return m;
  }
  static void pushVert(std::vector<float>& v, Vec3 p, Vec3 n) {
    v.insert(v.end(), {p.x, p.y, p.z, n.x, n.y, n.z});
  }
  static Mesh makeBox() {
    std::vector<float> v; std::vector<uint16_t> idx;
    const Vec3 normals[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (int f = 0; f < 6; f++) {
      Vec3 n = normals[f];
      Vec3 u = std::fabs(n.y) > 0.5f ? Vec3{1,0,0} : Vec3{0,1,0};
      Vec3 t = cross(u, n), b = cross(n, t);
      uint16_t base = (uint16_t)(v.size() / 6);
      const float signs[4][2] = {{-1,-1},{1,-1},{1,1},{-1,1}};
      for (auto& s : signs) {
        Vec3 p = n * 0.5f + t * (s[0] * 0.5f) + b * (s[1] * 0.5f);
        pushVert(v, p, n);
      }
      idx.insert(idx.end(), {base, (uint16_t)(base+1), (uint16_t)(base+2),
                             base, (uint16_t)(base+2), (uint16_t)(base+3)});
    }
    return upload(v, idx);
  }
  // Superficie de revolucao a partir de perfil (raio 0..1, y -0.5..0.5).
  // Normais suaves: media das normais dos segmentos vizinhos do perfil.
  static Mesh makeLathe(const std::vector<std::pair<float,float>>& profile, int seg) {
    std::vector<float> v; std::vector<uint16_t> idx;
    for (size_t p = 0; p < profile.size(); p++) {
      float r = profile[p].first, y = profile[p].second;
      float nr = 0, ny = 0;
      for (int side = -1; side <= 1; side += 2) {
        long q = (long)p + side;
        if (q < 0 || q >= (long)profile.size()) continue;
        float dr = (profile[q].first - r) * side;
        float dy = (profile[q].second - y) * side;
        float nl = std::hypot(dy, dr);
        if (nl == 0) continue;
        nr += dy / nl; ny += -dr / nl;
      }
      float nl = std::hypot(nr, ny);
      if (nl == 0) { nr = 0; ny = y > 0 ? 1.0f : -1.0f; }
      else { nr /= nl; ny /= nl; }
      if (r == 0) { nr = 0; ny = y > 0 ? 1.0f : -1.0f; }
      for (int i = 0; i <= seg; i++) {
        float a = i / (float)seg * 6.2831853f;
        float c = std::cos(a), s = std::sin(a);
        pushVert(v, {c * r, y, s * r}, {c * nr, ny, s * nr});
      }
    }
    for (size_t p = 0; p + 1 < profile.size(); p++)
      for (int i = 0; i < seg; i++) {
        uint16_t a = (uint16_t)(p * (seg + 1) + i), b = (uint16_t)(a + seg + 1);
        idx.insert(idx.end(), {a, b, (uint16_t)(a+1), (uint16_t)(a+1), b, (uint16_t)(b+1)});
      }
    return upload(v, idx);
  }
  static Mesh makeSphere(int seg, int rings) {
    std::vector<float> v; std::vector<uint16_t> idx;
    for (int r = 0; r <= rings; r++) {
      float phi = r / (float)rings * 3.14159265f;
      for (int s = 0; s <= seg; s++) {
        float th = s / (float)seg * 6.2831853f;
        Vec3 n{std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th)};
        pushVert(v, n * 0.5f, n);
      }
    }
    for (int r = 0; r < rings; r++)
      for (int s = 0; s < seg; s++) {
        uint16_t a = r * (seg + 1) + s, b = a + seg + 1;
        idx.insert(idx.end(), {a, b, (uint16_t)(a+1), (uint16_t)(a+1), b, (uint16_t)(b+1)});
      }
    return upload(v, idx);
  }
  // Anel plano com bisel (crista central levantada p/ pegar luz).
  static Mesh makeRing(int seg) {
    std::vector<float> v; std::vector<uint16_t> idx;
    const float rows[3][3] = {{0.40f, 0.0f, -0.55f},
                              {0.45f, 0.014f, 0.0f},
                              {0.50f, 0.0f, 0.55f}};  // raio, y, inclinacao normal
    for (auto& row : rows)
      for (int i = 0; i <= seg; i++) {
        float a = i / (float)seg * 6.2831853f;
        float c = std::cos(a), s = std::sin(a);
        Vec3 n = normalize(Vec3{c * row[2], 1.0f, s * row[2]});
        pushVert(v, {c * row[0], row[1], s * row[0]}, n);
      }
    for (int r = 0; r < 2; r++)
      for (int i = 0; i < seg; i++) {
        uint16_t a = (uint16_t)(r * (seg + 1) + i), b = (uint16_t)(a + seg + 1);
        idx.insert(idx.end(), {a, b, (uint16_t)(a+1),
                               (uint16_t)(a+1), b, (uint16_t)(b+1)});
      }
    return upload(v, idx);
  }

  // Fonte 3x5: 15 bits, linha a linha de cima para baixo.
  static const uint16_t* glyphFor(char ch) {
    struct Entry { char ch; uint16_t bits; };
    static const Entry kFont[] = {
        {'A',0b010101111101101},{'B',0b110101110101110},{'C',0b011100100100011},
        {'D',0b110101101101110},{'E',0b111100110100111},{'F',0b111100110100100},
        {'G',0b011100101101011},{'H',0b101101111101101},{'I',0b111010010010111},
        {'J',0b001001001101010},{'K',0b101110100110101},{'L',0b100100100100111},
        {'M',0b101111111101101},{'N',0b101111111111101},{'O',0b010101101101010},
        {'P',0b110101110100100},{'Q',0b010101101110011},{'R',0b110101110101101},
        {'S',0b011100010001110},{'T',0b111010010010010},{'U',0b101101101101111},
        {'V',0b101101101101010},{'W',0b101101111111101},{'X',0b101101010101101},
        {'Y',0b101101010010010},{'Z',0b111001010100111},
        {'0',0b111101101101111},{'1',0b010110010010111},{'2',0b110001010100111},
        {'3',0b110001010001110},{'4',0b101101111001001},{'5',0b111100110001110},
        {'6',0b011100110101010},{'7',0b111001010010010},{'8',0b010101010101010},
        {'9',0b010101011001110},
        {' ',0},{'.',0b000000000000010},{':',0b000010000010000},
        {'-',0b000000111000000},{'+',0b000010111010000},{'/',0b001001010100100},
        {'(',0b001010010010001},{')',0b100010010010100},{'!',0b010010010000010},
        {'%',0b101001010100101},{'\'',0b010010000000000},{'?',0b110001010000010},
        {'=',0b000111000111000},{'<',0b001010100010001},{'>',0b100010001010100},
    };
    if (ch >= 'a' && ch <= 'z') ch = ch - 'a' + 'A';
    for (auto& e : kFont) if (e.ch == ch) return &e.bits;
    return nullptr;
  }
};
