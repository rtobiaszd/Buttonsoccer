// Renderizacao OpenGL ES 3 minima: malhas unitarias, cor chapada com luz
// direcional simples e texto 3x5 desenhado como quads (sem fontes externas).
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
  bool init() {
    program_ = makeProgram(
        "#version 300 es\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec3 aNormal;\n"
        "uniform mat4 uModel; uniform mat4 uViewProj;\n"
        "out vec3 vNormal;\n"
        "void main(){ vNormal = mat3(uModel) * aNormal;\n"
        "  gl_Position = uViewProj * uModel * vec4(aPos,1.0); }\n",
        "#version 300 es\n"
        "precision mediump float;\n"
        "in vec3 vNormal; uniform vec3 uColor; uniform float uGamma; uniform float uAlpha; out vec4 oColor;\n"
        "void main(){ vec3 n = normalize(vNormal);\n"
        "  float diff = max(dot(n, normalize(vec3(0.35,0.85,0.4))), 0.0);\n"
        "  vec3 c = uColor * (0.42 + 0.68 * diff);\n"
        "  oColor = vec4(pow(c, vec3(uGamma)), uAlpha); }\n");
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
        "out vec3 vNormal; out vec2 vUv;\n"
        "void main(){ vNormal = mat3(uModel) * aNormal; vUv = aUv;\n"
        "  gl_Position = uViewProj * uModel * vec4(aPos,1.0); }\n",
        "#version 300 es\n"
        "precision mediump float;\n"
        "in vec3 vNormal; in vec2 vUv;\n"
        "uniform sampler2D uTex; uniform vec3 uTint; uniform float uGamma;\n"
        "out vec4 oColor;\n"
        "void main(){ vec3 n = normalize(vNormal);\n"
        "  float diff = max(dot(n, normalize(vec3(0.35,0.85,0.4))), 0.0);\n"
        "  vec3 c = texture(uTex, vUv).rgb * uTint * (0.42 + 0.68 * diff);\n"
        "  oColor = vec4(pow(c, vec3(uGamma)), 1.0); }\n");
    if (!program_ || !textProgram_ || !modelProgram_) return false;
    box_ = makeBox();
    cyl_ = makeCylinder(36);
    button_ = makeLathe({{0.0f,-0.5f},{0.80f,-0.5f},{1.0f,-0.15f},{0.90f,0.28f},{0.64f,0.5f},{0.0f,0.5f}}, 40);
    disc_ = makeLathe({{0.0f,-0.5f},{0.72f,-0.5f},{1.0f,-0.12f},{1.0f,0.12f},{0.72f,0.5f},{0.0f,0.5f}}, 36);
    sphere_ = makeSphere(24, 16);
    ring_ = makeRing(48);
    glGenBuffers(1, &textVbo_);
    return true;
  }

  void setGamma(float g) { gamma_ = g; }
  void beginFrame(const Mat4& viewProj) {
    viewProj_ = viewProj;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_BLEND);
  }

  void draw(const Mesh& mesh, const Mat4& model, Color color) {
    glUseProgram(program_);
    glUniformMatrix4fv(glGetUniformLocation(program_, "uModel"), 1, GL_FALSE, model.m);
    glUniformMatrix4fv(glGetUniformLocation(program_, "uViewProj"), 1, GL_FALSE, viewProj_.m);
    glUniform3f(glGetUniformLocation(program_, "uColor"), color.r, color.g, color.b);
    glUniform1f(glGetUniformLocation(program_, "uGamma"), gamma_);
    glUniform1f(glGetUniformLocation(program_, "uAlpha"), alpha_);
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
  void ring(Vec3 pos, float diameter, Color c) { draw(ring_, matCompose(pos, 0, {diameter, 1, diameter}), c); }
  void beam(Vec3 a, Vec3 b, float thickness, Color c) { draw(box_, matBeam(a, b, thickness), c); }
  void ellipsoid(Vec3 pos, Vec3 scale, Color c) { draw(sphere_, matCompose(pos, 0, scale), c); }
  // Variantes translucidas leves (feixes de luz, reflexos, rastros, chuva):
  // blend aditivo opcional, sem escrever profundidade. Sem pos-processo.
  void alphaBox(Vec3 pos, Vec3 scale, Color c, float alpha, bool additive = true, float rotY = 0) {
    beginAlpha(alpha, additive); box(pos, scale, c, rotY); endAlpha();
  }
  void alphaDisc(Vec3 pos, float diameter, float height, Color c, float alpha, bool additive = true) {
    beginAlpha(alpha, additive); disc(pos, diameter, height, c); endAlpha();
  }
  void alphaSphere(Vec3 pos, Vec3 scale, Color c, float alpha, bool additive = true) {
    beginAlpha(alpha, additive); ellipsoid(pos, scale, c); endAlpha();
  }
  void alphaBeam(Vec3 a, Vec3 b, float thickness, Color c, float alpha, bool additive = true) {
    beginAlpha(alpha, additive); beam(a, b, thickness, c); endAlpha();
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
                 Color tint = {1, 1, 1}) {
    if (!m.loaded) return;
    glUseProgram(modelProgram_);
    glUniformMatrix4fv(glGetUniformLocation(modelProgram_, "uModel"), 1,
                       GL_FALSE, model.m);
    glUniformMatrix4fv(glGetUniformLocation(modelProgram_, "uViewProj"), 1,
                       GL_FALSE, viewProj_.m);
    glUniform3f(glGetUniformLocation(modelProgram_, "uTint"),
                tint.r, tint.g, tint.b);
    glUniform1f(glGetUniformLocation(modelProgram_, "uGamma"), gamma_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m.tex);
    glUniform1i(glGetUniformLocation(modelProgram_, "uTex"), 0);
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
  GLuint program_ = 0, textProgram_ = 0, modelProgram_ = 0, textVbo_ = 0;
  Mesh box_, cyl_, sphere_, ring_, button_, disc_;
  Mat4 viewProj_ = matIdentity();
  float gamma_ = 1.0f;
  float alpha_ = 1.0f;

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
