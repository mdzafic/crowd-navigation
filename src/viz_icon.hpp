#pragma once

// Ikona prozora (naslovna traka + taskbar), crta se u kodu da ne treba fajl.
// Prozor (raylib) mora vec biti otvoren. three_d = narandzasti obrub, da se
// 3D prozor (crowd_viz3d) razlikuje od 2D (crowd_viz) u taskbaru.
void set_app_icon(bool three_d = false);
