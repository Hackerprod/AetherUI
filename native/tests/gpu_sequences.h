// Secuencias de cuadros que cambian poco a poco, para comprobar el repintado
// parcial de la GPU (T6.17). Las comparten aether.gpu-damage (Linux, emulación)
// y gpu_d3d11_selftest (Windows, cadena de intercambio real).
//
// Un cuadro es el fondo y una lista de piezas; cada pieza es una orden suelta o
// un ámbito cerrado (recorte, transformación, capa) sacado de las escenas de
// gpu_scenes.h, con su traslación y su opacidad. mutate() hace un cambio de los
// que hace una interfaz: mover, recolorear, meter, quitar, reordenar, cambiar
// una opacidad, desplazar varias piezas o cambiarlo todo.
#pragma once

#include "gpu_scenes.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

namespace aether::rendering::gpu_scenes {

struct Piece {
  std::vector<p::Command> commands;
  float dx{}, dy{}, opacity{1};
};

class Sequence {
 public:
  explicit Sequence(std::uint32_t seed) : rnd_{seed}, translucent_(seed % 2 == 0) {
    for (auto& s : scenes(30)) split(s.commands);
    auto text = text_scenes(12);
    masks_ = text.front().masks;  // todas las escenas de texto comparten las suyas
    for (auto& s : text) split(s.commands);
    fill(10);
  }
  const std::vector<Mask>& masks() const { return masks_; }
  Random& random() { return rnd_; }

  std::vector<p::Command> frame(float width, float height) const {
    std::vector<p::Command> out{p::Fill{{0, 0, width, height}, {}, {.95f, .94f, .9f, translucent_ ? .5f : 1.0f}}};
    for (const auto& piece : pieces_) {
      if (piece.opacity < 1) out.push_back(p::BeginOpacity{1, 0, piece.opacity});
      if (piece.dx != 0 || piece.dy != 0) out.push_back(p::PushTransform{{1, 0, 0, 1, piece.dx, piece.dy}});
      out.insert(out.end(), piece.commands.begin(), piece.commands.end());
      if (piece.dx != 0 || piece.dy != 0) out.push_back(p::PopTransform{});
      if (piece.opacity < 1) out.push_back(p::EndOpacity{1});
    }
    // Identidades de capa únicas y con su padre.
    std::uint64_t next = 0;
    std::vector<std::uint64_t> open;
    for (auto& c : out) {
      if (auto* b = std::get_if<p::BeginOpacity>(&c)) {
        b->id = ++next;
        b->parent = open.empty() ? 0 : open.back();
        open.push_back(b->id);
      } else if (auto* e = std::get_if<p::EndOpacity>(&c)) {
        e->id = open.back();
        open.pop_back();
      }
    }
    return out;
  }

  void mutate() {
    const auto kind = rnd_.next() % 20;
    if (pieces_.empty() || kind == 0) return fill(6 + rnd_.next() % 8);
    const std::size_t i = rnd_.next() % pieces_.size();
    Piece& piece = pieces_[i];
    if (kind < 6) {
      piece.dx += quarter(-6, 6);
      piece.dy += quarter(-6, 6);
    } else if (kind < 9) {
      recolor(piece);
    } else if (kind < 11) {
      pieces_.insert(pieces_.begin() + std::ptrdiff_t(i), any());
    } else if (kind < 13) {
      pieces_.erase(pieces_.begin() + std::ptrdiff_t(i));
    } else if (kind < 14) {
      std::swap(piece, pieces_[rnd_.next() % pieces_.size()]);
    } else if (kind < 16) {
      piece.opacity = rnd_.next() % 3 ? rnd_.range(.2f, .9f) : 1.0f;
    } else if (kind < 17) {  // desplaza varias seguidas, como un scroll
      const float dy = quarter(-12, 12);
      for (std::size_t k = i; k < pieces_.size() && k < i + 4; ++k) pieces_[k].dy += dy;
    } else if (kind < 18) {
      piece = any();
    }
    // El resto de las veces, el mismo cuadro.
  }

 private:
  // Trocea una escena en piezas cerradas; el fondo se queda fuera.
  void split(const std::vector<p::Command>& commands) {
    Piece piece;
    int depth = 0;
    for (std::size_t i = 0; i < commands.size(); ++i) {
      const auto& c = commands[i];
      if (depth == 0 && i == 0)
        if (const auto* f = std::get_if<p::Fill>(&c); f && f->rect.width >= float(width) && f->rect.height >= float(height)) continue;
      if (std::holds_alternative<p::PushClip>(c) || std::holds_alternative<p::PushTransform>(c) || std::holds_alternative<p::PushScroll>(c) ||
          std::holds_alternative<p::BeginOpacity>(c) || std::holds_alternative<p::BeginChunk>(c))
        ++depth;
      if (std::holds_alternative<p::PopClip>(c) || std::holds_alternative<p::PopTransform>(c) || std::holds_alternative<p::PopScroll>(c) ||
          std::holds_alternative<p::EndOpacity>(c) || std::holds_alternative<p::EndChunk>(c))
        --depth;
      piece.commands.push_back(c);
      if (depth == 0) library_.push_back(std::exchange(piece, {}));
    }
  }
  float quarter(float lo, float hi) { return std::round(rnd_.range(lo, hi) * 4) / 4; }
  Piece any() {
    Piece piece = library_[rnd_.next() % library_.size()];
    piece.dx = quarter(-30, 30);
    piece.dy = quarter(-30, 30);
    if (rnd_.next() % 6 == 0) piece.opacity = rnd_.range(.2f, .9f);
    return piece;
  }
  void fill(std::size_t n) {
    pieces_.clear();
    for (std::size_t i = 0; i < n; ++i) pieces_.push_back(any());
  }
  void recolor(Piece& piece) {
    const auto c = rnd_.color();
    auto& target = piece.commands[rnd_.next() % piece.commands.size()];
    if (auto* f = std::get_if<p::Fill>(&target)) f->color = c;
    if (auto* f = std::get_if<p::Stroke>(&target)) f->color = c;
    if (auto* f = std::get_if<p::Text>(&target)) f->color = c;
    if (auto* f = std::get_if<p::BoxShadow>(&target)) f->shadow.color = {c.r, c.g, c.b, c.a};
    if (auto* f = std::get_if<p::LinearGradientFill>(&target)) f->stops.back().color = c;
    if (auto* f = std::get_if<p::BackdropFilter>(&target)) f->steps.back().amount *= .5f + c.r;
    if (auto* f = std::get_if<p::BorderGroup>(&target))
      for (auto& s : f->sides) s.color = c;
  }

  Random rnd_;
  bool translucent_;  // fondo que deja ver lo que el repintado no borre
  std::vector<Piece> library_, pieces_;
  std::vector<Mask> masks_;
};

}  // namespace aether::rendering::gpu_scenes
