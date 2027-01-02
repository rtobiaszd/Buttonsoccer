// Renderizacao OpenGL ES 3: malhas unitarias, iluminacao por pixel
// (luminaria quente de tres cupulas + preenchimento frio + ambiente
// hemisferico), materiais com rugosidade/especular/ruido/veio/emissivo
// e texto 3x5 desenhado como quads (sem fontes externas).
// Sem shadow map: sombra de contato e reflexos sao geometria translucida
// barata, para manter o desempenho no Quest (inclusive Quest 2).
#pragma once
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/log.h>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "BilharVR", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "BilharVR", __VA_ARGS__)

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

// Modelo com quaternion (bola rolando: calota/faixa giram com ela).
inline Mat4 matComposeQuat(Vec3 pos, float qw, float qx, float qy, float qz,
                           Vec3 scale) {
  float xx = qx * qx, yy = qy * qy, zz = qz * qz;
  float xy = qx * qy, xz = qx * qz, yz = qy * qz;
  float wx = qw * qx, wy = qw * qy, wz = qw * qz;
  Mat4 r = matIdentity();
  r.m[0] = (1 - 2 * (yy + zz)) * scale.x;
  r.m[1] = 2 * (xy + wz) * scale.x;
  r.m[2] = 2 * (xz - wy) * scale.x;
  r.m[4] = 2 * (xy - wz) * scale.y;
  r.m[5] = (1 - 2 * (xx + zz)) * scale.y;
  r.m[6] = 2 * (yz + wx) * scale.y;
  r.m[8] = 2 * (xz + wy) * scale.z;
  r.m[9] = 2 * (yz - wx) * scale.z;
  r.m[10] = (1 - 2 * (xx + yy)) * scale.z;
  r.m[12] = pos.x; r.m[13] = pos.y; r.m[14] = pos.z;
  return r;
}
// Vetor local girado pelo quaternion (eixos da calota do numero).
inline Vec3 quatRotate(float qw, float qx, float qy, float qz, Vec3 v) {
  Vec3 q{qx, qy, qz};
  Vec3 t = cross(q, v) * 2.0f;
  return v + t * qw + cross(q, t);
}

struct Color { float r, g, b; };

// Material fisico simples (por pixel, Blinn-Phong):
//  roughness 0 = espelho/resina polida, 1 = fosco (feltro, giz)
//  specular  forca do brilho especular da luminaria
//  noise     microtextura procedural (fiapo do feltro, poro do giz...)
//  grain     veio de madeira procedural ao longo do eixo maior da peca
//  fresnel   brilho rasante (feltro encerado, verniz, resina)
//  metal     0 dieletrico, 1 metal (especular tingido pela cor)
//  emissive  luz propria (lampada, neon, guia de mira, HUD)
struct Material {
  float roughness = 0.68f;
  float specular = 0.20f;
  float noise = 0.04f;
  float grain = 0.0f;
  float fresnel = 0.10f;
  float metal = 0.0f;
  float noiseScale = 140.0f;  // frequencia da microtextura (1/m)
  Color emissive{0.0f, 0.0f, 0.0f};
};
inline Material matMatte(float rough = 0.9f) {
  Material m; m.roughness = rough; m.specular = 0.05f; m.noise = 0.06f;
  m.fresnel = 0.05f; return m;
}
inline Material matFelt() {  // fosco com fiapo e brilho encerado rasante
  Material m; m.roughness = 0.94f; m.specular = 0.05f; m.noise = 0.20f;
  m.noiseScale = 320.0f; m.fresnel = 0.28f; return m;
}
inline Material matWoodVarnish() {  // madeira envernizada com veio
  Material m; m.roughness = 0.34f; m.specular = 0.45f; m.noise = 0.04f;
  m.grain = 0.65f; m.fresnel = 0.24f; return m;
}
inline Material matWoodSatin() {
  Material m; m.roughness = 0.48f; m.specular = 0.28f; m.noise = 0.05f;
  m.grain = 0.55f; m.fresnel = 0.16f; return m;
}
inline Material matResin() {  // bola de resina/marfim polido
  Material m; m.roughness = 0.12f; m.specular = 0.60f; m.noise = 0.015f;
  m.noiseScale = 260.0f; m.fresnel = 0.38f; return m;
}
inline Material matMetal(float rough = 0.30f) {  // latao, aco, ouro
  Material m; m.roughness = rough; m.specular = 0.80f; m.noise = 0.03f;
  m.fresnel = 0.30f; m.metal = 0.92f; return m;
}
inline Material matChalk() {  // giz poroso
  Material m; m.roughness = 0.96f; m.specular = 0.02f; m.noise = 0.28f;
  m.noiseScale = 420.0f; m.fresnel = 0.03f; return m;
}
inline Material matEmissive(Color e, float rough = 0.5f) {
  Material m; m.roughness = rough; m.specular = 0.10f; m.noise = 0.0f;
  m.fresnel = 0.10f; m.emissive = e; return m;
}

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

namespace renderdetail {
// Trecho comum dos shaders de fragmento (cor chapada e modelo texturizado
// recebem o mesmo tratamento de luz/material).
inline const char* kFragCommon =
    "precision highp float;\n"
    "in vec3 vNormal; in vec3 vWorld; in vec3 vLocal; in vec3 vScale;\n"
    "uniform vec4 uMat;   // roughness, specular, noise, grain\n"
    "uniform vec4 uMat2;  // fresnel, metal, noiseScale, lit\n"
    "uniform vec3 uEmissive;\n"
    "uniform vec3 uEye; uniform vec3 uLamp; uniform vec3 uLampAxis;\n"
    "uniform vec3 uFillDir;\n"
    "uniform float uGamma; uniform float uAlpha;\n"
    "out vec4 oColor;\n"
    "float hash21(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7)))"
    " * 43758.5453123); }\n"
    "float vnoise(vec2 p){ vec2 i = floor(p); vec2 f = fract(p);\n"
    "  f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), f.x),\n"
    "             mix(hash21(i + vec2(0.0, 1.0)),"
    "                 hash21(i + vec2(1.0, 1.0)), f.x), f.y); }\n"
    "vec3 shade(vec3 albedo){\n"
    "  vec3 n = normalize(vNormal);\n"
    "  if (!gl_FrontFacing) n = -n;\n"
    "  float rough = clamp(uMat.x, 0.03, 1.0);\n"
    "  // Microtextura procedural no plano dominante da superficie.\n"
    "  // fwidth apaga o detalhe longe para nao cintilar no VR.\n"
    "  if (uMat.z > 0.001) {\n"
    "    vec3 an = abs(n);\n"
    "    vec2 sp = (an.y >= an.x && an.y >= an.z) ? vWorld.xz\n"
    "              : (an.x >= an.z ? vWorld.zy : vWorld.xy);\n"
    "    vec2 mp = sp * uMat2.z;\n"
    "    float fade = clamp(1.4 - fwidth(mp.x) - fwidth(mp.y), 0.0, 1.0);\n"
    "    float micro = vnoise(mp);\n"
    "    float mottle = vnoise(sp * 6.5 + 13.1);\n"
    "    albedo *= 1.0 + (micro - 0.5) * uMat.z * 1.5 * fade\n"
    "                  + (mottle - 0.5) * uMat.z * 0.9;\n"
    "    rough = clamp(rough + (micro - 0.5) * uMat.z * 0.35 * fade,"
    "                  0.03, 1.0);\n"
    "  }\n"
    "  // Veio de madeira: linhas ao longo do eixo maior da peca, com\n"
    "  // ondulacao de ruido. Em pecas verticais/longas (taco, perna)\n"
    "  // as linhas correm ao redor do eixo.\n"
    "  if (uMat.w > 0.001) {\n"
    "    vec3 metric = vLocal * vScale;\n"
    "    float phase;\n"
    "    if (vScale.y >= vScale.x && vScale.y >= vScale.z) {\n"
    "      float ang = atan(vLocal.z + 0.0001, vLocal.x + 0.0001);\n"
    "      float wob = vnoise(vec2(ang * 2.2, metric.y * 5.0));\n"
    "      phase = ang * 7.0 + wob * 3.0;\n"
    "    } else {\n"
    "      float crossC = vScale.z >= vScale.x ? metric.x : metric.z;\n"
    "      float alongC = vScale.z >= vScale.x ? metric.z : metric.x;\n"
    "      float wob = vnoise(vec2(alongC * 3.0, crossC * 3.0));\n"
    "      phase = crossC * 165.0 + wob * 9.0;\n"
    "    }\n"
    "    float fade = clamp(1.6 - fwidth(phase) * 0.45, 0.0, 1.0);\n"
    "    float line = smoothstep(0.35, 0.95, sin(phase)) * 0.65\n"
    "               + smoothstep(0.1, 0.9, sin(phase * 0.31 + 1.7)) * 0.35;\n"
    "    albedo *= 1.0 - uMat.w * (0.05 + 0.26 * line) * fade\n"
    "                  + uMat.w * 0.04 * (1.0 - line);\n"
    "    rough = clamp(rough + line * uMat.w * 0.12 * fade, 0.03, 1.0);\n"
    "  }\n"
    "  if (uMat2.w < 0.5) return albedo * 0.96 + uEmissive;  // HUD/menu\n"
    "  vec3 v = normalize(uEye - vWorld);\n"
    "  float ndv = max(dot(n, v), 0.0);\n"
    "  float fres = pow(1.0 - ndv, 5.0);\n"
    "  float shininess = exp(mix(log(240.0), log(6.0), rough));\n"
    "  float specStrength = uMat.y * mix(2.4, 0.35, rough);\n"
    "  vec3 specTint = mix(vec3(1.0), albedo, uMat2.y);\n"
    "  // Ambiente hemisferico: teto quente, piso escuro.\n"
    "  vec3 light = mix(vec3(0.14, 0.10, 0.07), vec3(0.26, 0.235, 0.20),\n"
    "                   n.y * 0.5 + 0.5);\n"
    "  vec3 spec = vec3(0.0);\n"
    "  // Tres cupulas da luminaria sobre a mesa (luz principal quente).\n"
    "  vec3 lampCol = vec3(1.0, 0.82, 0.58);\n"
    "  for (int i = 0; i < 3; i++) {\n"
    "    vec3 lp = uLamp + uLampAxis * (float(i) - 1.0) * 0.85;\n"
    "    vec3 ld = lp - vWorld;\n"
    "    float dist = length(ld);\n"
    "    vec3 l = ld / max(dist, 0.001);\n"
    "    float atten = 1.0 / (1.0 + 0.38 * dist * dist);\n"
    "    float wrap = mix(0.06, 0.55, rough);\n"
    "    float diff = clamp((dot(n, l) + wrap) / (1.0 + wrap), 0.0, 1.0);\n"
    "    diff = pow(diff, mix(1.2, 0.8, rough));\n"
    "    light += lampCol * diff * atten * 0.55;\n"
    "    vec3 h = normalize(l + v);\n"
    "    float ndh = max(dot(n, h), 0.0);\n"
    "    spec += lampCol * atten * pow(ndh, shininess) * specStrength\n"
    "            * (0.45 + 0.55 * fres) * specTint\n"
    "            * smoothstep(-0.05, 0.25, dot(n, l));\n"
    "  }\n"
    "  // Preenchimento frio do salao (sem especular forte).\n"
    "  vec3 fl = normalize(uFillDir);\n"
    "  float fdiff = clamp((dot(n, fl) + 0.35) / 1.35, 0.0, 1.0);\n"
    "  light += vec3(0.35, 0.45, 0.62) * fdiff * 0.16;\n"
    "  vec3 fh = normalize(fl + v);\n"
    "  spec += vec3(0.45, 0.55, 0.75) * pow(max(dot(n, fh), 0.0), shininess)\n"
    "          * specStrength * 0.18 * specTint;\n"
    "  // Poco de luz quente sobre a mesa (queda suave, eliptico).\n"
    "  vec2 rel = vWorld.xz - uLamp.xz;\n"
    "  vec2 axis = normalize(uLampAxis.xz + vec2(0.0001, 0.0));\n"
    "  float along = dot(rel, axis);\n"
    "  float across = dot(rel, vec2(-axis.y, axis.x));\n"
    "  float pool = exp(-((along / 1.95) * (along / 1.95)\n"
    "                   + (across / 1.05) * (across / 1.05)));\n"
    "  light += lampCol * pool * max(n.y, 0.0) * 0.15;\n"
    "  // Brilho rasante (fresnel): feltro encerado, verniz, resina.\n"
    "  float sheen = pow(1.0 - ndv, 3.0) * uMat2.x;\n"
    "  spec += lampCol * sheen * (0.06 + 0.20 * pool) * specTint;\n"
    "  vec3 c = albedo * light + spec + uEmissive;\n"
    "  c = c / (1.0 + max(c - 1.0, vec3(0.0)) * 0.35);  // ombro suave\n"
    "  return c;\n"
    "}\n";
}  // namespace renderdetail

class Renderer {
 public:
  bool init() {
    const char* vert =
        "#version 300 es\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec3 aNormal;\n"
        "uniform mat4 uModel; uniform mat4 uViewProj;\n"
        "out vec3 vNormal; out vec3 vWorld; out vec3 vLocal; out vec3 vScale;\n"
        "void main(){ vec4 wp = uModel * vec4(aPos, 1.0);\n"
        "  vWorld = wp.xyz; vLocal = aPos;\n"
        "  vNormal = mat3(uModel) * aNormal;\n"
        "  vScale = vec3(length(uModel[0].xyz), length(uModel[1].xyz),\n"
        "                length(uModel[2].xyz));\n"
        "  gl_Position = uViewProj * wp; }\n";
    program_ = makeProgram(
        vert,
        (std::string("#version 300 es\n") + renderdetail::kFragCommon +
         "uniform vec3 uColor;\n"
         "void main(){ vec3 c = shade(uColor);\n"
         "  oColor = vec4(pow(max(c, vec3(0.0)), vec3(uGamma)), uAlpha); }\n")
            .c_str());
    textProgram_ = makeProgram(
        "#version 300 es\n"
        "layout(location=0) in vec3 aPos;\n"
        "uniform mat4 uViewProj;\n"
        "void main(){ gl_Position = uViewProj * vec4(aPos,1.0); }\n",
        "#version 300 es\n"
        "precision mediump float;\n"
        "uniform vec3 uColor; uniform float uGamma; out vec4 oColor;\n"
        "void main(){ oColor = vec4(pow(uColor, vec3(uGamma)),1.0); }\n");
    modelProgram_ = makeProgram(
        "#version 300 es\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec3 aNormal;\n"
        "layout(location=2) in vec2 aUv;\n"
        "uniform mat4 uModel; uniform mat4 uViewProj;\n"
        "out vec3 vNormal; out vec3 vWorld; out vec3 vLocal; out vec3 vScale;\n"
        "out vec2 vUv;\n"
        "void main(){ vec4 wp = uModel * vec4(aPos, 1.0);\n"
        "  vWorld = wp.xyz; vLocal = aPos; vUv = aUv;\n"
        "  vNormal = mat3(uModel) * aNormal;\n"
        "  vScale = vec3(length(uModel[0].xyz), length(uModel[1].xyz),\n"
        "                length(uModel[2].xyz));\n"
        "  gl_Position = uViewProj * wp; }\n",
        (std::string("#version 300 es\n") + renderdetail::kFragCommon +
         "in vec2 vUv;\n"
         "uniform sampler2D uTex; uniform vec3 uTint;\n"
         "void main(){ vec3 c = shade(texture(uTex, vUv).rgb * uTint);\n"
         "  oColor = vec4(pow(max(c, vec3(0.0)), vec3(uGamma)), uAlpha); }\n")
            .c_str());
    if (!program_ || !textProgram_ || !modelProgram_) return false;
    locs_ = cacheLocs(program_);
    modelLocs_ = cacheLocs(modelProgram_);
    textLocViewProj_ = glGetUniformLocation(textProgram_, "uViewProj");
    textLocColor_ = glGetUniformLocation(textProgram_, "uColor");
    textLocGamma_ = glGetUniformLocation(textProgram_, "uGamma");
    box_ = makeBox();
    cyl_ = makeCylinder(48);
    button_ = makeLathe({{0.0f,-0.5f},{0.80f,-0.5f},{1.0f,-0.15f},{0.90f,0.28f},{0.64f,0.5f},{0.0f,0.5f}}, 48);
    disc_ = makeLathe({{0.0f,-0.5f},{0.72f,-0.5f},{1.0f,-0.12f},{1.0f,0.12f},{0.72f,0.5f},{0.0f,0.5f}}, 48);
    sphere_ = makeSphere(44, 30);
    ring_ = makeRing(64);
    torus_ = makeTorus(56, 18);
    // Faixa de bola listrada: trecho da esfera (sem tampa/flange).
    sphereBand_ = makeLathe({{0.421f,-0.270f},{0.466f,-0.180f},{0.492f,-0.090f},
                             {0.500f,0.0f},{0.492f,0.090f},{0.466f,0.180f},
                             {0.421f,0.270f}}, 48);
    // Calota branca do numero, colada na esfera.
    sphereCap_ = makeLathe({{0.290f,0.407f},{0.220f,0.449f},{0.140f,0.480f},
                            {0.0f,0.500f}}, 40);
    // Garganta da cacapa: funil de couro descendo para a rede.
    funnel_ = makeLathe({{0.20f,-0.50f},{0.24f,-0.38f},{0.34f,-0.05f},
                         {0.46f,0.28f},{0.50f,0.50f}}, 48);
    // Taco torneado em duas pecas (perfil de raio, y -0.5 ponta .. 0.5 fim).
    cueShaft_ = makeLathe({{0.0f,-0.5f},{0.170f,-0.5f},{0.185f,-0.44f},
                           {0.205f,-0.15f},{0.245f,0.12f},{0.300f,0.38f},
                           {0.335f,0.5f},{0.0f,0.5f}}, 36);
    cueButt_ = makeLathe({{0.0f,-0.5f},{0.335f,-0.5f},{0.360f,-0.30f},
                          {0.400f,-0.05f},{0.435f,0.25f},{0.460f,0.44f},
                          {0.420f,0.5f},{0.0f,0.5f}}, 36);
    glGenBuffers(1, &textVbo_);
    return true;
  }

  void setGamma(float g) { gamma_ = g; }
  // Luz/olho no espaco das coordenadas desenhadas (a mesa gira por
  // matriz, entao o chamador converte olho/luminaria para esse espaco).
  void setLighting(Vec3 eye, Vec3 lamp, Vec3 lampAxis, Vec3 fillDir) {
    eye_ = eye; lamp_ = lamp; lampAxis_ = lampAxis; fillDir_ = fillDir;
  }
  void setLit(bool lit) { lit_ = lit; }  // false = HUD/menu legivel
  void setMaterial(const Material& m) { material_ = m; }
  void resetMaterial() { material_ = Material(); }
  void beginFrame(const Mat4& viewProj) {
    viewProj_ = viewProj;
    lit_ = true;
    resetMaterial();
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_BLEND);
  }

  void draw(const Mesh& mesh, const Mat4& model, Color color) {
    glUseProgram(program_);
    glUniformMatrix4fv(locs_.model, 1, GL_FALSE, model.m);
    glUniformMatrix4fv(locs_.viewProj, 1, GL_FALSE, viewProj_.m);
    glUniform3f(locs_.color, color.r, color.g, color.b);
    setCommonUniforms(locs_);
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
  void box(Vec3 pos, Vec3 scale, Color c, const Material& m, float rotY = 0) {
    Material prev = material_; material_ = m; box(pos, scale, c, rotY); material_ = prev;
  }
  void cyl(Vec3 pos, Vec3 scale, Color c) { draw(cyl_, matCompose(pos, 0, scale), c); }
  void cyl(Vec3 pos, Vec3 scale, Color c, const Material& m) {
    Material prev = material_; material_ = m; cyl(pos, scale, c); material_ = prev;
  }
  // Botao tronco-conico com bisel (perfil de torno), diametro/altura em metros.
  void button(Vec3 pos, float diameter, float height, Color c, float rotY = 0) {
    draw(button_, matCompose(pos, rotY, {diameter * 0.5f, height, diameter * 0.5f}), c);
  }
  // Disco achatado com bisel lateral (bola do futebol de botao).
  void disc(Vec3 pos, float diameter, float height, Color c, float rotY = 0) {
    draw(disc_, matCompose(pos, rotY, {diameter * 0.5f, height, diameter * 0.5f}), c);
  }
  void disc(Vec3 pos, float diameter, float height, Color c, const Material& m) {
    Material prev = material_; material_ = m; disc(pos, diameter, height, c); material_ = prev;
  }
  void sphere(Vec3 pos, float diameter, Color c) { draw(sphere_, matCompose(pos, 0, {diameter, diameter, diameter}), c); }
  void sphere(Vec3 pos, float diameter, Color c, const Material& m) {
    Material prev = material_; material_ = m; sphere(pos, diameter, c); material_ = prev;
  }
  void ring(Vec3 pos, float diameter, Color c) { draw(ring_, matCompose(pos, 0, {diameter, 1, diameter}), c); }
  void ring(Vec3 pos, float diameter, Color c, const Material& m) {
    Material prev = material_; material_ = m; ring(pos, diameter, c); material_ = prev;
  }
  // Aro toroidal (latao da cacapa, aneis da rede): heightScale achata o tubo.
  void torus(Vec3 pos, float diameter, float heightScale, Color c,
             const Material& m) {
    Material prev = material_; material_ = m;
    draw(torus_, matCompose(pos, 0, {diameter, diameter * heightScale, diameter}), c);
    material_ = prev;
  }
  // Faixa esferica da bola listrada e calota do numero (diametro da bola).
  void sphereBand(Vec3 pos, float diameter, Color c, const Material& m) {
    Material prev = material_; material_ = m;
    draw(sphereBand_, matCompose(pos, 0, {diameter, diameter, diameter}), c);
    material_ = prev;
  }
  void sphereCap(Vec3 pos, float diameter, Color c, const Material& m) {
    Material prev = material_; material_ = m;
    draw(sphereCap_, matCompose(pos, 0, {diameter, diameter, diameter}), c);
    material_ = prev;
  }
  // Esfera/faixa/calota orientadas pelo quaternion da bola rolando.
  void sphereQuat(Vec3 pos, float diameter, Color c, const Material& m,
                  float qw, float qx, float qy, float qz) {
    Material prev = material_; material_ = m;
    draw(sphere_, matComposeQuat(pos, qw, qx, qy, qz,
                                 {diameter, diameter, diameter}), c);
    material_ = prev;
  }
  void sphereBandQuat(Vec3 pos, float diameter, Color c, const Material& m,
                      float qw, float qx, float qy, float qz) {
    Material prev = material_; material_ = m;
    draw(sphereBand_, matComposeQuat(pos, qw, qx, qy, qz,
                                     {diameter, diameter, diameter}), c);
    material_ = prev;
  }
  void sphereCapQuat(Vec3 pos, float diameter, Color c, const Material& m,
                     float qw, float qx, float qy, float qz) {
    Material prev = material_; material_ = m;
    draw(sphereCap_, matComposeQuat(pos, qw, qx, qy, qz,
                                    {diameter, diameter, diameter}), c);
    material_ = prev;
  }
  void ellipsoidQuat(Vec3 pos, Vec3 scale, Color c, const Material& m,
                     float qw, float qx, float qy, float qz) {
    Material prev = material_; material_ = m;
    draw(sphere_, matComposeQuat(pos, qw, qx, qy, qz, scale), c);
    material_ = prev;
  }
  // Garganta afunilada da cacapa.
  void funnel(Vec3 pos, float diameter, float height, Color c,
              const Material& m) {
    Material prev = material_; material_ = m;
    draw(funnel_, matCompose(pos, 0, {diameter, height, diameter}), c);
    material_ = prev;
  }
  void beam(Vec3 a, Vec3 b, float thickness, Color c) { draw(box_, matBeam(a, b, thickness), c); }
  void beam(Vec3 a, Vec3 b, float thickness, Color c, const Material& m) {
    Material prev = material_; material_ = m; beam(a, b, thickness, c); material_ = prev;
  }
  // Cilindro entre dois pontos (nariz da almofada, fios da rede, virola).
  void rod(Vec3 a, Vec3 b, float radius, Color c, const Material& m) {
    Material prev = material_; material_ = m;
    draw(cyl_, matBeam(a, b, radius * 2.0f), c);
    material_ = prev;
  }
  // Taco: haste afunilada (ponta->juncao) e cabo (juncao->soleira),
  // perfis torneados; thickness = diametro maximo de cada peca.
  void cueShaft(Vec3 tip, Vec3 joint, float thickness, Color c,
                const Material& m) {
    Material prev = material_; material_ = m;
    draw(cueShaft_, matBeam(tip, joint, thickness), c);
    material_ = prev;
  }
  void cueButt(Vec3 joint, Vec3 butt, float thickness, Color c,
               const Material& m) {
    Material prev = material_; material_ = m;
    draw(cueButt_, matBeam(joint, butt, thickness), c);
    material_ = prev;
  }
  void ellipsoid(Vec3 pos, Vec3 scale, Color c) { draw(sphere_, matCompose(pos, 0, scale), c); }
  void ellipsoidRot(Vec3 pos, Vec3 scale, float rotY, Color c,
                    const Material& m) {
    Material prev = material_; material_ = m;
    draw(sphere_, matCompose(pos, rotY, scale), c);
    material_ = prev;
  }
  // Variantes translucidas leves (feixes de luz, reflexos, rastros, chuva):
  // blend aditivo opcional, sem escrever profundidade. Sem pos-processo.
  void alphaBox(Vec3 pos, Vec3 scale, Color c, float alpha, bool additive = true, float rotY = 0) {
    beginAlpha(alpha, additive); box(pos, scale, c, rotY); endAlpha();
  }
  void alphaDisc(Vec3 pos, float diameter, float height, Color c, float alpha, bool additive = true) {
    beginAlpha(alpha, additive); disc(pos, diameter, height, c); endAlpha();
  }
  void alphaDisc(Vec3 pos, float diameter, float height, Color c, float alpha,
                 bool additive, const Material& m) {
    Material prev = material_; material_ = m;
    alphaDisc(pos, diameter, height, c, alpha, additive);
    material_ = prev;
  }
  void alphaSphere(Vec3 pos, Vec3 scale, Color c, float alpha, bool additive = true) {
    beginAlpha(alpha, additive); ellipsoid(pos, scale, c); endAlpha();
  }
  void alphaSphere(Vec3 pos, Vec3 scale, Color c, float alpha, bool additive,
                   const Material& m) {
    Material prev = material_; material_ = m;
    alphaSphere(pos, scale, c, alpha, additive);
    material_ = prev;
  }
  void alphaBeam(Vec3 a, Vec3 b, float thickness, Color c, float alpha, bool additive = true) {
    beginAlpha(alpha, additive); beam(a, b, thickness, c); endAlpha();
  }
  void alphaBeam(Vec3 a, Vec3 b, float thickness, Color c, float alpha,
                 bool additive, const Material& m) {
    Material prev = material_; material_ = m;
    alphaBeam(a, b, thickness, c, alpha, additive);
    material_ = prev;
  }
  void alphaEllipsoidRot(Vec3 pos, Vec3 scale, float rotY, Color c,
                         float alpha, bool additive, const Material& m) {
    Material prev = material_; material_ = m;
    beginAlpha(alpha, additive);
    draw(sphere_, matCompose(pos, rotY, scale), c);
    endAlpha();
    material_ = prev;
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
    drawTextVerts(verts, c);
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
    drawTextVerts(verts, c);
  }

  // Texto num plano tangente qualquer (numero colado na calota da bola
  // rolando): right = direcao de leitura, down = direcao das linhas.
  void textBasis(const std::string& s, Vec3 center, float charH, Color c,
                 Vec3 right, Vec3 down) {
    float px = charH / 5.0f;
    float charW = px * 4.0f;
    float totalW = charW * (float)s.size() - px;
    std::vector<float> verts;
    auto push = [&](float lx, float ly) {
      Vec3 p = center + right * lx + down * ly;
      verts.insert(verts.end(), {p.x, p.y, p.z});
    };
    for (size_t i = 0; i < s.size(); i++) {
      const uint16_t* glyph = glyphFor(s[i]);
      if (!glyph) continue;
      for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++) {
          if (!((*glyph >> (14 - (row * 3 + col))) & 1)) continue;
          float x = -totalW * 0.5f + i * charW + col * px;
          float y = -charH * 0.5f + row * px;
          push(x, y); push(x + px, y); push(x + px, y + px);
          push(x, y); push(x + px, y + px); push(x, y + px);
        }
    }
    if (verts.empty()) return;
    drawTextVerts(verts, c);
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
    // Filtro anisotropico (se o headset expuser): textura da mesa legivel
    // em angulo rasante, custo pequeno.
    const char* exts = (const char*)glGetString(GL_EXTENSIONS);
    if (exts && std::strstr(exts, "GL_EXT_texture_filter_anisotropic")) {
      GLfloat maxAniso = 1.0f;
      glGetFloatv(0x84FF, &maxAniso);  // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
      glTexParameterf(GL_TEXTURE_2D, 0x84FE,  // GL_TEXTURE_MAX_ANISOTROPY_EXT
                      maxAniso > 4.0f ? 4.0f : maxAniso);
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB565, (GLsizei)texW, (GLsizei)texH, 0,
                 GL_RGB, GL_UNSIGNED_SHORT_5_6_5, tex);
    glGenerateMipmap(GL_TEXTURE_2D);
    m.indexCount = (int)nIdx;
    m.loaded = true;
    LOGI("modelo %s: %u tris", path, nIdx / 3);
    return m;
  }

  void drawModel(const ModelMesh& m, const Mat4& model,
                 Color tint = {1, 1, 1}) {
    drawModel(m, model, tint, material_);
  }
  void drawModel(const ModelMesh& m, const Mat4& model, Color tint,
                 const Material& mat) {
    if (!m.loaded) return;
    Material prev = material_;
    material_ = mat;
    glUseProgram(modelProgram_);
    glUniformMatrix4fv(modelLocs_.model, 1, GL_FALSE, model.m);
    glUniformMatrix4fv(modelLocs_.viewProj, 1, GL_FALSE, viewProj_.m);
    glUniform3f(modelLocs_.color, tint.r, tint.g, tint.b);
    setCommonUniforms(modelLocs_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m.tex);
    glUniform1i(modelLocs_.tex, 0);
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
    material_ = prev;
  }

 private:
  struct Locs {
    GLint model = -1, viewProj = -1, color = -1, tex = -1;
    GLint mat = -1, mat2 = -1, emissive = -1;
    GLint eye = -1, lamp = -1, lampAxis = -1, fillDir = -1;
    GLint gamma = -1, alpha = -1;
  };
  static Locs cacheLocs(GLuint prog) {
    Locs l;
    l.model = glGetUniformLocation(prog, "uModel");
    l.viewProj = glGetUniformLocation(prog, "uViewProj");
    l.color = glGetUniformLocation(prog, "uColor");
    if (l.color < 0) l.color = glGetUniformLocation(prog, "uTint");
    l.tex = glGetUniformLocation(prog, "uTex");
    l.mat = glGetUniformLocation(prog, "uMat");
    l.mat2 = glGetUniformLocation(prog, "uMat2");
    l.emissive = glGetUniformLocation(prog, "uEmissive");
    l.eye = glGetUniformLocation(prog, "uEye");
    l.lamp = glGetUniformLocation(prog, "uLamp");
    l.lampAxis = glGetUniformLocation(prog, "uLampAxis");
    l.fillDir = glGetUniformLocation(prog, "uFillDir");
    l.gamma = glGetUniformLocation(prog, "uGamma");
    l.alpha = glGetUniformLocation(prog, "uAlpha");
    return l;
  }
  void setCommonUniforms(const Locs& l) {
    glUniform4f(l.mat, material_.roughness, material_.specular,
                material_.noise, material_.grain);
    glUniform4f(l.mat2, material_.fresnel, material_.metal,
                material_.noiseScale, lit_ ? 1.0f : 0.0f);
    glUniform3f(l.emissive, material_.emissive.r, material_.emissive.g,
                material_.emissive.b);
    glUniform3f(l.eye, eye_.x, eye_.y, eye_.z);
    glUniform3f(l.lamp, lamp_.x, lamp_.y, lamp_.z);
    glUniform3f(l.lampAxis, lampAxis_.x, lampAxis_.y, lampAxis_.z);
    glUniform3f(l.fillDir, fillDir_.x, fillDir_.y, fillDir_.z);
    glUniform1f(l.gamma, gamma_);
    glUniform1f(l.alpha, alpha_);
  }
  void drawTextVerts(const std::vector<float>& verts, Color c) {
    glUseProgram(textProgram_);
    glUniformMatrix4fv(textLocViewProj_, 1, GL_FALSE, viewProj_.m);
    glUniform3f(textLocColor_, c.r, c.g, c.b);
    glUniform1f(textLocGamma_, gamma_);
    glBindBuffer(GL_ARRAY_BUFFER, textVbo_);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(verts.size() / 3));
    glDisableVertexAttribArray(0);
  }

  GLuint program_ = 0, textProgram_ = 0, modelProgram_ = 0, textVbo_ = 0;
  Locs locs_, modelLocs_;
  GLint textLocViewProj_ = -1, textLocColor_ = -1, textLocGamma_ = -1;
  Mesh box_, cyl_, sphere_, ring_, button_, disc_;
  Mesh torus_, sphereBand_, sphereCap_, funnel_, cueShaft_, cueButt_;
  Mat4 viewProj_ = matIdentity();
  float gamma_ = 1.0f;
  float alpha_ = 1.0f;
  bool lit_ = true;
  Material material_;
  Vec3 eye_{0.0f, 1.6f, 0.0f};
  Vec3 lamp_{0.0f, 2.27f, -1.25f};
  Vec3 lampAxis_{0.0f, 0.0f, 1.0f};
  Vec3 fillDir_{-0.55f, 0.50f, 0.80f};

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
  static Mesh makeCylinder(int seg) {
    std::vector<float> v; std::vector<uint16_t> idx;
    for (int i = 0; i <= seg; i++) {
      float a = i / (float)seg * 6.2831853f;
      Vec3 n{std::cos(a), 0, std::sin(a)};
      pushVert(v, {n.x * 0.5f, -0.5f, n.z * 0.5f}, n);
      pushVert(v, {n.x * 0.5f, 0.5f, n.z * 0.5f}, n);
    }
    for (int i = 0; i < seg; i++) {
      uint16_t a = i * 2;
      idx.insert(idx.end(), {a, (uint16_t)(a+2), (uint16_t)(a+1),
                             (uint16_t)(a+1), (uint16_t)(a+2), (uint16_t)(a+3)});
    }
    for (int cap = 0; cap < 2; cap++) {
      float y = cap ? 0.5f : -0.5f;
      Vec3 n{0, cap ? 1.0f : -1.0f, 0};
      uint16_t center = (uint16_t)(v.size() / 6);
      pushVert(v, {0, y, 0}, n);
      for (int i = 0; i <= seg; i++) {
        float a = i / (float)seg * 6.2831853f;
        pushVert(v, {std::cos(a) * 0.5f, y, std::sin(a) * 0.5f}, n);
      }
      for (int i = 0; i < seg; i++) {
        uint16_t a = center + 1 + i;
        if (cap) idx.insert(idx.end(), {center, (uint16_t)(a+1), a});
        else idx.insert(idx.end(), {center, a, (uint16_t)(a+1)});
      }
    }
    return upload(v, idx);
  }
  // Superficie de revolucao a partir de perfil (raio 0..1, y -0.5..0.5).
  static Mesh makeLathe(const std::vector<std::pair<float,float>>& profile, int seg) {
    std::vector<float> v; std::vector<uint16_t> idx;
    for (size_t p = 0; p < profile.size(); p++) {
      float r = profile[p].first, y = profile[p].second;
      // Normal pelo segmento vizinho do perfil.
      size_t q = p + 1 < profile.size() ? p + 1 : p - 1;
      float dr = profile[q].first - r, dy = profile[q].second - y;
      if (p + 1 >= profile.size()) { dr = -dr; dy = -dy; }
      float nl = std::hypot(dy, dr); if (nl == 0) nl = 1;
      float nr = dy / nl, ny = -dr / nl;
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
  static Mesh makeRing(int seg) {
    std::vector<float> v; std::vector<uint16_t> idx;
    for (int i = 0; i <= seg; i++) {
      float a = i / (float)seg * 6.2831853f;
      float c = std::cos(a), s = std::sin(a);
      pushVert(v, {c * 0.42f, 0, s * 0.42f}, {0, 1, 0});
      pushVert(v, {c * 0.5f, 0, s * 0.5f}, {0, 1, 0});
    }
    for (int i = 0; i < seg; i++) {
      uint16_t a = i * 2;
      idx.insert(idx.end(), {a, (uint16_t)(a+2), (uint16_t)(a+1),
                             (uint16_t)(a+1), (uint16_t)(a+2), (uint16_t)(a+3)});
    }
    return upload(v, idx);
  }
  // Toro no plano XZ (diametro externo 1, tubo de raio 0.10).
  static Mesh makeTorus(int seg, int tubeSeg) {
    std::vector<float> v; std::vector<uint16_t> idx;
    const float major = 0.40f, minor = 0.10f;
    for (int i = 0; i <= seg; i++) {
      float a = i / (float)seg * 6.2831853f;
      float ca = std::cos(a), sa = std::sin(a);
      for (int j = 0; j <= tubeSeg; j++) {
        float b = j / (float)tubeSeg * 6.2831853f;
        float cb = std::cos(b), sb = std::sin(b);
        Vec3 n{ca * cb, sb, sa * cb};
        Vec3 p{ca * (major + minor * cb), minor * sb, sa * (major + minor * cb)};
        pushVert(v, p, n);
      }
    }
    for (int i = 0; i < seg; i++)
      for (int j = 0; j < tubeSeg; j++) {
        uint16_t a = (uint16_t)(i * (tubeSeg + 1) + j);
        uint16_t b = (uint16_t)(a + tubeSeg + 1);
        idx.insert(idx.end(), {a, b, (uint16_t)(a + 1),
                               (uint16_t)(a + 1), b, (uint16_t)(b + 1)});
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
