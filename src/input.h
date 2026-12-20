#pragma once
namespace dmvr {
void Input_Configure(bool enabled, float turnPxPerSec);
// A appeler a chaque Present : lit les manettes (Xr_GetInput) et injecte clavier/souris dans le jeu.
void Input_Tick();
void Input_SetFitHmd(bool on, int height);
// dllmain.cpp : ecrit la resolution adaptee au casque dans le registre du jeu (prochain lancement) et memorise le champ de vision
void Cfg_FitGameRes(bool on, int height, float halfH, float halfV);   // rendu adapte au casque : resolution du jeu au format des yeux
// Ajoute un angle (degres, positif = gauche) au lacet du joueur (angles du moteur).
void Input_AddYaw(float deg);
void Input_SetYaw(float deg);   // lacet absolu du joueur (degres)
void Input_SetSnapDeg(float deg);
void Input_SetTurn(bool smooth, float degPerSec);   // rotation fluide au lieu des crans
void Input_SetInvertPitch(bool inv);                   // inverse le tangage envoye au jeu (cordes/echelles)
void Input_SetArrowPitch(float deg);                  // inclinaison ajoutee a la visee a l arc (+ = vers le haut)
bool Input_BowTrigger();                              // gachette droite enfoncee avec un arc en main
void Input_SetRoomMove(int fwd, int left);   // deplacement demande par le suivi du corps (-1/0/1), applique si le stick gauche est au repos
bool Input_RoomMoveActive();                  // vrai si ces touches sont (ou viennent d'etre) appliquees
bool Input_Moving();                          // une direction de deplacement est demandee (stick gauche, suivi du corps ou clavier)
// Epee : coup declenche par un geste rapide de la main droite (vitesse en m/s, relative a la tete).
// heavy : lever l'epee puis frapper = attaque lourde ; parry : epee en travers devant soi = parade.
void Input_SetSwing(bool on, float speed, bool heavy, bool parry, float heavyTime);
// true pendant qu'un geste d'epee maintient une action (parade, charge, coup) : la pose des doigts/de l'arme n'est pas memorisee.
bool Input_GestureHeld();
bool Input_MeleeHeld();                 // arme de melee en main
void Input_SetHeavyAnim(bool on);
void Input_SetWeights(float sword, float dagger, float staff, float shield, bool clickLock);   // poids des armes (0..1), curseur fige au clic
void Input_SetHeadBob(bool on);   // balancement de tete du jeu en marchant
float Input_LensPower();
constexpr float LENS_MIN = 1.2f, LENS_MAX = 2.5f;   // limites du grossissement de la loupe            // grossissement de la loupe (1,2 a 2,5)
bool Input_Zoom();                 // arc en main, gachette gauche tenue
bool Input_LensLift();             // visee relevee (loupe ouverte, et jusqu'au depart de la fleche)
const char* Input_WeaponName();   // classe de l'arme active, "(aucune)" mains vides, "?" pas encore lue
void Input_SetExtraCmds(const char* cmds);   // commandes console de l'ini, envoyees une fois en jeu

void Input_SetFastWater(bool on);         // eau sans reflets : gros gain d'images en exterieur
void Input_StartBench();                  // mesure de performances : essaie les reglages graphiques un par un
void Input_BenchFrame(double gameMs, double totalMs);
void Input_CheatSkillPoints(int n);        // triche (menu avance) : ajoute des points de competence
void Input_SetShieldParry(float below);   // hauteur minimale de la parade au bouclier (m sous les yeux)
bool Input_Armed();   // une arme est en main (melee ou arc) ; faux : mains nues ou sort
bool Input_HeavyState(unsigned* seq, bool* charging, unsigned long* since);   // attaque lourde en cours (melee) : numero, gachette tenue, ms depuis la fin de la charge   // attaque lourde : 1 pendant la charge et la frappe, puis fondu vers 0 (0 = main pilotee par la manette seule)
bool Input_DaggerHeld();   // dagues en main : les deux mains suivent l animation
void Input_SetHeavyHaptics(bool on);
void Input_SetSwingDir(bool on);   // direction du coup d epee : touche de deplacement injectee selon le geste
// Arc : halo + vibrations de tension de la corde ; drawTime = temps de tension pour un tir a pleine puissance (s).
void Input_SetBowFx(bool on, float drawTime);
// Alertes PV/mana bas (halos, anneau lumineux, battement de coeur) : seuils en % du maximum.
void Input_SetAlerts(bool on, float hpPct, float manaPct);
// Delai (ms) sans molette apres lequel la barre d'objets est consideree en veille.
void Input_SetBarIdle(int ms);
// Main qui tient l'arme affichee (0 = gauche pour l'arc/arbalete, 1 = droite).
int Input_ViewmodelHand();
// Entite client de l'arme active (nullptr si aucune).
void* Input_WeaponEntity();
// PV et mana du joueur local (valeurs courantes et maximums). false si indisponibles.
bool Input_PlayerStats(float* hp, float* maxHp, float* mana, float* maxMana);
// Contenu de la barre d'objets du bas (9 cases) : nom traduit et quantite. Retourne le nombre de cases occupees.
struct BeltSlot { bool used, active; int count; wchar_t name[48]; char model[96]; };   // active : objet actuellement en main
int Input_ReadBelt(BeltSlot out[9]);
}
