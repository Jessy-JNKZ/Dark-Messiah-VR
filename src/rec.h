#pragma once
// Clips GIF : l'image de l'oeil gauche, panneaux du mod compris (HUD, roue, jauges...), recomposee puis ecrite en GIF anime.
#include <d3d11.h>
#include <string>

namespace dmvr {
// Une surface a dessiner, exprimee dans le meme repere que la camera (OpenXR : x droite, y haut, -z devant).
struct RecLayer {
  ID3D11Texture2D* tex;          // derniere image de la swapchain de la couche
  int rx, ry, rw, rh;            // partie utilisee de la texture
  float pos[3], quat[4];         // centre (quad) ou centre de l'arc (cylindre)
  bool cyl;
  float w, h;                    // quad : taille en metres
  float radius, angle, aspect;   // cylindre : rayon, ouverture (rad), largeur de l'arc / hauteur
  bool blend, straight;          // transparence ; alpha non premultiplie
};
struct RecCam { float pos[3], quat[4]; float tanX, tanY; };   // demi-champ (tangentes)

void Rec_Init(const std::wstring& modDir);
void Rec_Toggle();               // demarre un clip, ou arrete celui en cours
bool Rec_Due();                  // un clip est en cours et une image est attendue
void Rec_Frame(const RecCam& cam, const RecLayer* layers, int n);   // fil de rendu
}  // namespace dmvr
