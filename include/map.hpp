#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "orca.hpp"   // Vec2

namespace crowd
{
    // 8 susjeda celije: k < 4 ortogonalni, k >= 4 dijagonale.
    inline constexpr int NB_DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    inline constexpr int NB_DY[8] = {0, 0, 1, -1, 1, -1, 1, -1};

    // Koordinate: x udesno, y PREMA DOLJE (red 0 u fajlu je gore).
    // Æelija (cx, cy) zauzima [cx*cell, (cx+1)*cell] x [cy*cell, (cy+1)*cell].
    //
    // Segment a->b: slobodan prostor je uvijek na strani gdje je
    // det(b - a, p - a) > 0 (isti det kao u orca.cpp).
    struct Segment
    {
        Vec2 a, b;
    };

    struct Map
    {
        int w = 0, h = 0;
        float cell = 1.0f;
        std::vector<std::uint8_t> wall;     // w*h, 1 = zid
        std::vector<std::uint8_t> spawn;    // w*h, 1 = S
        std::vector<std::uint8_t> goal;     // w*h, 1 = G
        std::vector<Segment> segments;      // granice zidova

        // Tacni zidovi (mapa iz poligona, vidi rasterize): slobodan prostor je
        // unija free_polys minus unija obstacle_polys, segments su tacne ivice
        // tog prostora, a blocked() racuna geometrijski. Mreza celija (wall)
        // tada sluzi samo navigacijskim poljima i rasporedu agenata.
        bool exact = false;
        std::vector<std::vector<Vec2>> free_polys, obstacle_polys;
        bool freeAt(float x, float y) const noexcept;   // tacka u slobodnom prostoru

        // Samo za exact mapu: bit k u cross[celija] = potez od centra celije do
        // centra susjeda k (smjerovi NB_DX/NB_DY) presijeca tacni zid. Prepreka
        // tanja od celije (npr. ostar vrh) ne zauzme nijedan centar celije, pa
        // bi bez ovoga navigacijsko polje vodilo agente kroz nju.
        std::vector<std::uint8_t> cross;
        bool crossesWall(int cx, int cy, int k) const noexcept
        {
            return exact && ((cross[static_cast<std::size_t>(cy) * w + cx] >> k) & 1u);
        }

        bool isWall(int cx, int cy) const noexcept;     // izvan mape = zid
        bool blocked(float x, float y) const noexcept;  // koordinate -> æelija
        bool blocked(float x, float y, float r) const noexcept;  // krug radijusa r sijeèe zid

        float widthWorld()  const noexcept { return static_cast<float>(w) * cell; }
        float heightWorld() const noexcept { return static_cast<float>(h) * cell; }

        // Vraæa false i popunjava err ako je mapa neispravna.
        static bool parse(const std::string& text, Map& out, std::string& err,
                          float cell = 1.0f);
        // Fajl sa ekstenzijom .poly se cita kao PolyMap i rasterizuje
        // (velicina celije tada dolazi iz fajla, argument cell se ignorise).
        static bool load(const std::string& path, Map& out, std::string& err,
                         float cell = 1.0f);
    };

    // ---- Mapa zadana poligonima (rucno crtanje u crowd_viz / .poly fajl) ----
    // Koordinate u metrima, isti sistem kao Map (x udesno, y prema dolje).
    // Poligon je zatvorena polyline: zadnja tacka se spaja s prvom.
    enum class PolyKind : std::uint8_t
    {
        Space,      // unutrasnjost = slobodan prostor (vise poligona = unija)
        Obstacle    // unutrasnjost = zid (oduzima se od prostora)
    };

    struct PolyShape
    {
        PolyKind kind = PolyKind::Space;
        std::vector<Vec2> pts;
    };

    struct PolyMap
    {
        float width = 0.f, height = 0.f;   // velicina svijeta [m]
        float cell = 1.0f;                 // velicina celije mreze [m]
        std::vector<PolyShape> shapes;

        // Format (jedna naredba po redu, '#' = komentar, zarez = razmak):
        //   size W H
        //   cell C                          (opcionalno, default 1)
        //   space    x0 y0 x1 y1 x2 y2 ...  (bar 3 tacke)
        //   obstacle x0 y0 ...
        // Redovi 'spawn' i 'goal' iz starijih fajlova se preskacu (startovi i
        // ciljevi se biraju u simulaciji, kao i za ostale mape).
        static bool parse(const std::string& text, PolyMap& out, std::string& err);
        static bool load(const std::string& path, PolyMap& out, std::string& err);
        std::string toText() const;
        bool save(const std::string& path, std::string& err) const;
    };

    // Tacka unutar poligona (pravilo parnosti, ray casting).
    bool pointInPolygon(const std::vector<Vec2>& poly, float x, float y) noexcept;

    // Rasterizacija u mrezu celija: celija je slobodna ako joj je centar u nekom
    // Space poligonu i ni u jednom Obstacle poligonu; sve slobodne celije su
    // i S i G. Rub mape je zid i dobija segmente kao i ostali zidovi.
    // Mapa iz rasterize ima exact = true: zidovi u simulaciji su tacne linije
    // poligona, a celije sluze samo za navigacijska polja.
    bool rasterize(const PolyMap& pm, Map& out, std::string& err);

    // Triangulacija jednostavnog poligona (ear clipping), za iscrtavanje.
    // Vraca listu trouglova (po 3 tacke); za samopresijecajuci poligon moze
    // vratiti samo dio trouglova.
    std::vector<Vec2> triangulate(const std::vector<Vec2>& poly);
}