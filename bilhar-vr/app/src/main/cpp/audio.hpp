// Som sintetizado do Bilhar VR: nenhum asset, nenhum custo.
// Sintese pura e testavel no host (tests/bilhar_test.cpp); a saida AAudio
// fica em main.cpp. A fila e SPSC sem trava: a thread do jogo enfileira
// notas e o callback de audio mistura, sem bloquear o render.
// Mesmo desenho do audio.hpp do futebol de botao, timbres de bilhar:
// estalo seco da tacada, clique fenolico bola-bola, baque da tabela e
// a bola caindo na cacapa (clique + baques descendentes).
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace bvaudio {

enum Sound {
  kClick,     // selecao no menu/loja
  kChalk,     // comecar a puxar o taco (giz/ponteira)
  kCueHit,    // tacada: ponteira na branca (forca 0..1)
  kBallClack, // bola x bola, clique fenolico (forca 0..1)
  kCushion,   // bola x tabela, baque grave (forca 0..1)
  kPocket,    // bola caindo na cacapa (forca 0..1)
  kPoint,     // ponto de carambola / outro jogador conectou
  kFoul,      // falta (branca encaçapada, sem tocar etc.)
  kWin,       // vitoria: arpejo ascendente
  kLose,      // derrota: notas descendentes
  kBuy,       // compra na loja (moedas)
  kError,     // saldo insuficiente / acao negada / tacada cancelada
};

enum Wave { kSine = 0, kNoise = 1 };

struct Note {
  float freq = 440.0f;   // Hz inicial (ruido: 400..4000 = abertura do filtro)
  float freqEnd = 440.0f;
  float delay = 0.0f;    // segundos ate comecar
  float duration = 0.1f; // segundos
  float amplitude = 0.3f;
  int wave = kSine;
};

inline float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }

// Partitura de cada som. Amplitudes conservadoras (pico somado < ~0,9 antes
// do limitador) para nao estourar no alto-falante do Quest. Impactos sao
// curtos e agudos como bolas fenolicas de verdade; tabela e cacapa, graves.
inline std::vector<Note> scoreFor(Sound sound, float strength) {
  float s = clamp01(strength);
  switch (sound) {
    case kClick:
      return {{1800, 1200, 0, 0.05f, 0.22f, kSine}};
    case kChalk:
      // Atrito curto do giz, bem baixinho.
      return {{2600, 1800, 0, 0.07f, 0.07f, kNoise}};
    case kCueHit:
      // Estalo seco da ponteira + clique da branca saindo.
      return {{2400 + 900 * s, 1500, 0, 0.035f, 0.22f + 0.38f * s, kSine},
              {3200, 2000, 0, 0.025f, 0.08f + 0.16f * s, kNoise}};
    case kBallClack:
      // Clique fenolico: fundamental aguda curtissima + ressonancia.
      return {{3000 + 700 * s, 2200, 0, 0.030f, 0.14f + 0.42f * s, kSine},
              {1750, 1400, 0, 0.055f, 0.06f + 0.18f * s, kSine},
              {3600, 2400, 0, 0.018f, 0.05f + 0.12f * s, kNoise}};
    case kCushion:
      // Baque abafado da tabela de borracha/madeira.
      return {{170 + 90 * s, 105, 0, 0.11f, 0.12f + 0.34f * s, kSine},
              {700, 420, 0, 0.04f, 0.04f + 0.10f * s, kNoise}};
    case kPocket:
      // Bola entra: clique na boca, cai e rola no coletor (baques).
      return {{1500, 1000, 0, 0.04f, 0.16f + 0.20f * s, kSine},
              {320, 190, 0.09f, 0.10f, 0.20f + 0.22f * s, kSine},
              {240, 150, 0.20f, 0.12f, 0.14f + 0.16f * s, kSine},
              {900, 500, 0.09f, 0.16f, 0.05f + 0.07f * s, kNoise}};
    case kPoint:
      return {{783.99f, 783.99f, 0, 0.16f, 0.20f, kSine},
              {1046.50f, 1046.50f, 0.11f, 0.30f, 0.20f, kSine}};
    case kFoul:
      return {{329.63f, 311.13f, 0, 0.20f, 0.20f, kSine},
              {261.63f, 246.94f, 0.16f, 0.32f, 0.20f, kSine}};
    case kWin: {
      std::vector<Note> n;
      const float arp[4] = {523.25f, 659.25f, 783.99f, 1046.50f};
      for (int i = 0; i < 4; i++)
        n.push_back({arp[i], arp[i], 0.13f * i, 0.45f, 0.20f, kSine});
      n.push_back({700, 1400, 0, 0.9f, 0.08f, kNoise});  // aplauso leve
      return n;
    }
    case kLose: {
      std::vector<Note> n;
      const float desc[3] = {392.0f, 329.63f, 261.63f};
      for (int i = 0; i < 3; i++)
        n.push_back({desc[i], desc[i] * 0.97f, 0.17f * i, 0.38f, 0.18f, kSine});
      return n;
    }
    case kBuy:
      return {{987.77f, 987.77f, 0, 0.16f, 0.20f, kSine},
              {1318.51f, 1318.51f, 0.09f, 0.30f, 0.20f, kSine}};
    case kError:
      return {{196, 175, 0, 0.18f, 0.22f, kSine}};
  }
  return {};
}

class Mixer {
 public:
  // Thread do jogo: enfileira as notas do som (descarta se a fila encher,
  // nunca bloqueia nem aloca no caminho quente alem da partitura).
  void play(Sound sound, float strength = 0.5f) {
    for (const Note& note : scoreFor(sound, strength)) push(note);
  }
  int queuedForTest() const {
    int h = head_.load(std::memory_order_acquire);
    int t = tail_.load(std::memory_order_acquire);
    return (t - h + kQueueSize) % kQueueSize;
  }
  // Callback de audio: mistura `frames` quadros intercalados em `out`.
  void render(float* out, int frames, int channels, int sampleRate) {
    if (!out || frames <= 0 || channels <= 0 || sampleRate <= 0) return;
    drainQueue();
    const float dt = 1.0f / (float)sampleRate;
    for (int i = 0; i < frames; i++) {
      float sample = 0.0f;
      for (Voice& v : voices_) {
        if (!v.active) continue;
        if (v.note.delay > 0) { v.note.delay -= dt; continue; }
        float t = v.age;
        if (t >= v.note.duration) { v.active = false; continue; }
        float frac = t / v.note.duration;
        float freq = v.note.freq + (v.note.freqEnd - v.note.freq) * frac;
        float value;
        if (v.note.wave == kNoise) {
          v.noise ^= v.noise << 13; v.noise ^= v.noise >> 17; v.noise ^= v.noise << 5;
          float raw = (float)(v.noise & 0xffff) / 32768.0f - 1.0f;
          float coeff = std::max(0.02f, std::min(0.9f, freq / 6000.0f));
          v.lowpass += coeff * (raw - v.lowpass);
          value = v.lowpass * 1.8f;
        } else {
          v.phase += 2.0f * 3.14159265f * freq * dt;
          if (v.phase > 6.2831853f) v.phase -= 6.2831853f;
          value = std::sin(v.phase);
        }
        float attack = std::min(1.0f, t / 0.003f);
        float decay = std::exp(-3.2f * frac);
        sample += value * v.note.amplitude * attack * decay;
        v.age += dt;
      }
      // Limitador suave: nunca passa de +-1, sem clip duro.
      float limited = std::tanh(sample * 1.15f);
      for (int c = 0; c < channels; c++) out[i * channels + c] = limited;
    }
  }

 private:
  static constexpr int kQueueSize = 128;
  static constexpr int kMaxVoices = 32;
  struct Voice {
    Note note;
    float age = 0, phase = 0, lowpass = 0;
    uint32_t noise = 0x9e3779b9u;
    bool active = false;
  };
  Note queue_[kQueueSize];
  std::atomic<int> head_{0}, tail_{0};
  Voice voices_[kMaxVoices];
  uint32_t voiceSeed_ = 1;

  void push(const Note& note) {
    int t = tail_.load(std::memory_order_relaxed);
    int next = (t + 1) % kQueueSize;
    if (next == head_.load(std::memory_order_acquire)) return;  // fila cheia
    queue_[t] = note;
    tail_.store(next, std::memory_order_release);
  }
  void drainQueue() {
    int h = head_.load(std::memory_order_relaxed);
    int t = tail_.load(std::memory_order_acquire);
    while (h != t) {
      Voice* slot = nullptr;
      for (Voice& v : voices_) if (!v.active) { slot = &v; break; }
      if (!slot) slot = &voices_[0];  // rouba a voz mais antiga (indice 0)
      *slot = Voice{};
      slot->note = queue_[h];
      slot->active = true;
      slot->noise = 0x9e3779b9u * (++voiceSeed_) | 1u;
      h = (h + 1) % kQueueSize;
    }
    head_.store(h, std::memory_order_release);
  }
};

}  // namespace bvaudio
