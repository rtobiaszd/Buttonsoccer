// Som sintetizado do Futebol de Botao VR: nenhum asset, nenhum custo.
// Sintese pura e testavel no host (tests/physics_test.cpp); a saida AAudio
// fica em main.cpp. A fila e SPSC sem trava: a thread do jogo enfileira
// notas e o callback de audio mistura, sem bloquear o render.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fbaudio {

enum Sound {
  kClick,       // selecao no menu/loja/time
  kGrab,        // agarrar o botao para mirar
  kFlick,       // peteleco (forca 0..1)
  kImpact,      // botao x botao / tabela (forca 0..1)
  kBallImpact,  // botao x bola-disco (forca 0..1)
  kGoalFor,     // gol seu: apito + arpejo + torcida (ruido)
  kGoalAgainst, // gol contra: apito curto + notas descendentes
  kWhistle,     // apito curto (inicio/intervalo)
  kWhistleEnd,  // tres apitos (fim de jogo)
  kBuy,         // compra na loja (moedas)
  kError,       // saldo insuficiente / acao negada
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
// do limitador) para nao estourar no alto-falante do Quest.
inline std::vector<Note> scoreFor(Sound sound, float strength) {
  float s = clamp01(strength);
  switch (sound) {
    case kClick:
      return {{1800, 1200, 0, 0.05f, 0.22f, kSine}};
    case kGrab:
      return {{900, 700, 0, 0.04f, 0.16f, kSine}};
    case kFlick:
      // Estalo da palheta + sopro curto proporcional a forca.
      return {{1500, 900, 0, 0.05f, 0.25f + 0.35f * s, kSine},
              {900 + 1600 * s, 500, 0, 0.10f + 0.10f * s, 0.10f + 0.22f * s, kNoise}};
    case kImpact:
      return {{240 + 320 * s, 130, 0, 0.09f, 0.14f + 0.45f * s, kSine},
              {1200, 700, 0, 0.03f, 0.06f + 0.18f * s, kNoise}};
    case kBallImpact:
      return {{650 + 500 * s, 380, 0, 0.07f, 0.12f + 0.38f * s, kSine},
              {2200, 1400, 0, 0.025f, 0.05f + 0.14f * s, kNoise}};
    case kGoalFor: {
      std::vector<Note> n = {{2200, 2350, 0, 0.28f, 0.20f, kSine},
                             {700, 1400, 0, 1.15f, 0.13f, kNoise}};
      const float arp[4] = {523.25f, 659.25f, 783.99f, 1046.50f};
      for (int i = 0; i < 4; i++)
        n.push_back({arp[i], arp[i], 0.10f + 0.13f * i, 0.42f, 0.20f, kSine});
      return n;
    }
    case kGoalAgainst: {
      std::vector<Note> n = {{2200, 2100, 0, 0.20f, 0.16f, kSine}};
      const float desc[3] = {392.0f, 329.63f, 261.63f};
      for (int i = 0; i < 3; i++)
        n.push_back({desc[i], desc[i] * 0.97f, 0.08f + 0.16f * i, 0.34f, 0.18f, kSine});
      return n;
    }
    case kWhistle:
      return {{2250, 2350, 0, 0.32f, 0.20f, kSine}};
    case kWhistleEnd:
      return {{2250, 2350, 0.00f, 0.22f, 0.20f, kSine},
              {2250, 2350, 0.32f, 0.22f, 0.20f, kSine},
              {2250, 2400, 0.64f, 0.55f, 0.22f, kSine}};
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

}  // namespace fbaudio
