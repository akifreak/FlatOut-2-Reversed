# Lesbarer Spielcode

Hier stehen 61 Funktionen von FlatOut 2, von Hand in C11 nachgebaut: die 3D-Mathematik
unter [math/](math/), die Physik starrer Körper unter [physics/](physics/) und das Rad
unter [vehicle/](vehicle/). Jede Funktion liefert für dieselben Eingaben bitgenau
dasselbe Ergebnis wie der automatisch erzeugte Code aus `build/gen/`. Die Tests prüfen
das. Sieben Funktionen ersetzen im Spiel bereits ihren erzeugten Zwilling, die übrigen
sind geprüft, laufen aber noch nicht im Spiel. Der erzeugte Code dient als Referenz
und kann bei jedem neuen Lauf von `lift.sh` überschrieben werden.

## Ein Beispiel zum Einstieg

In [matrix.c](math/matrix.c) baut `fo2_rotation_z` eine Drehung um die Z-Achse auf.
Die ersten drei Zeilen enthalten die gedrehten Achsen, die vierte die Position
des Ursprungs. Bei einer Vierteldrehung wird aus der positiven X-Richtung
die positive Y-Richtung. [test_matrix.c](../tests/math/test_matrix.c) prüft
das anhand konkreter Zahlen.

So lässt sich eine Orientierung setzen und anschließend eine Position eintragen.

```c
#include "math/euler.h"

void set_pose(float pose[16], float x, float y, float z, float angle_y)
{
    fo2_euler_to_matrix(pose, 0.0f, angle_y, 0.0f);
    pose[12] = x;
    pose[13] = y;
    pose[14] = z;
}
```

Die Reihenfolge ist wichtig. Die Euler-Funktion setzt die Position auf null.
[fo2_quat_to_matrix](math/quaternion.c) lässt dagegen die drei Positionswerte im
Ziel stehen. Wer diese Funktion für eine neue Matrix benutzt, muss die Position
selbst initialisieren.

Die Matrizen sind zeilenweise gespeichert. Ein Punkt wird als Zeilenvektor von
links multipliziert. Bei `left * right` wirkt also zuerst `left`, dann `right`.
Alle Winkel sind im Bogenmaß angegeben. Die Daten im Speicher sind `float`.
Die Recomp rechnet intern oft mit `double`. Explizite Umwandlungen nach `float`
bilden die Stellen nach, an denen das Spiel Zwischenergebnisse im Speicher ablegt.

## Zuordnung zum Spiel

Die Adressen beziehen sich auf die vom Projekt verwendete 32-Bit-EXE. In `build/gen/`
heißt zum Beispiel die Funktion an `0x0052A170` dort `sub_0052A170`. Jede C-Funktion
nennt ihre Adresse im Kommentar darüber.

| Datei | Funktionen | Adressen | Aufgabe |
| --- | --- | --- | --- |
| [matrix.c](math/matrix.c) | 6 | `0x0052A250`–`0x0052A920` | Drehungen um X, Y, Z und um eine beliebige Achse, 4×4-Produkte |
| [euler.c](math/euler.c) | 1 | `0x0052A6D0` | Nacheinander um X, Y und Z drehen (`WheelMatrix`) |
| [quaternion.c](math/quaternion.c) | 3 | `0x0052A170`–`0x0052AE30` | Quaternion ↔ Matrix, Quaternion aus Achse und Winkel |
| [interpolation.c](math/interpolation.c) | 1 | `0x0052AEA0` | Zwischen zwei Orientierungen überblenden (Slerp) |
| [transform.c](math/transform.c) | 3 | `0x0052A850`–`0x0052AA70` | Transformationen verknüpfen, relative Lage zweier Objekte |
| [basis.c](math/basis.c) | 4 | `0x0052AB10`–`0x0052AC80` | Produkte nur der 3×3-Drehanteile, auch transponiert |
| [conversion.c](math/conversion.c) | 4 | `0x00529F30`–`0x0052A4B0` | Invertieren, Orthonormieren, gepufferte Produkte |
| [dynamics.c](physics/dynamics.c) | 5 | `0x00564240`–`0x0056AA90` | Starrer Körper: anlegen, Trägheit, ein Zeitschritt |
| [joint_list.c](physics/joint_list.c) | 3 | `0x00564A20`–`0x00564AA0` | Die Gelenkliste eines Körpers pflegen |
| [body.c](physics/body.c) | 3 | `0x00564ED0`–`0x005650C0` | Gelenkpunkte und -achsen in Körperkoordinaten |
| [hinge.c](physics/hinge.c) | 7 | `0x00565220`–`0x0056DDD0` | Scharniergelenk und sein Begrenzungsmotor |
| [constraints.c](physics/constraints.c) | 4 | `0x00564B40`–`0x005657C0` | Zeilen für den Gleichungslöser |
| [motor.c](physics/motor.c) | 1 | `0x0056DE30` | Motor und Anschläge eines Gelenks im Löser |
| [overlap.c](physics/overlap.c) | 1 | `0x0056D830` | Überschneiden sich zwei gedrehte Quader? |
| [sweep.c](physics/sweep.c) | 8 | `0x0056D6D0`–`0x0056F060` | Sortierte Listen, um nahe Objekte schnell zu finden |
| [solver.c](physics/solver.c) | 3 | `0x00572CE0`–`0x00572E60` | Hilfsrechnungen des Gleichungslösers |
| [wheel.c](vehicle/wheel.c) | 4 | `0x0044D940`–`0x0044DFA0` | Rad: einrichten, zurücksetzen, drehen, Schwerkraft |

[handling.h](vehicle/handling.h) beschreibt außerdem die Fahrzeugwerte, die das Spiel
aus den Handling-Dateien liest. Felder, deren Bedeutung noch unklar ist, heißen
`unknown_` mit ihrem Abstand vom Anfang der Struktur.

## Im Spiel eingebunden

Sieben Funktionen ersetzen beim Linken ihren erzeugten Zwilling. Ein kleiner Adapter in
[rotation_guest.c](../tools/recomp/rotation_guest.c) und
[physics_guest.c](../tools/recomp/physics_guest.c) übernimmt die Register des Spiels,
ruft die C-Funktion auf und hinterlässt Register, Flags und Stack genau so wie das
Original. Die Liste steht in [readable.sh](../tools/recomp/readable.sh) und gilt für
Linux und Windows.

| Adresse | C-Funktion |
| --- | --- |
| `0x0052A5E0`, `0x0052A630`, `0x0052A680` | `fo2_rotation_x`, `_y`, `_z` |
| `0x005643B0` | `fo2_body_reset_motion` |
| `0x00565220` | `fo2_joint_init` |
| `0x0056AA90` | `fo2_body_set_inertia` |
| `0x0056DD90` | `fo2_limit_motor_init` |

## Ein Fund unterwegs

Beim Nachbau von [motor.c](physics/motor.c) wich das Original vom erzeugten Code ab.
Stößt ein Gelenk an einen Anschlag, prallt es im Original an beiden Anschlägen zurück,
jeweils mit eigenem Faktor. Im erzeugten Code fehlte der Rückprall am unteren Anschlag.
Ursache war ein Fehler im Rekompilierer: Er behandelte einen Fließkommavergleich so,
als setze er die Flags der CPU. Derselbe Fehler steckte an zwei Stellen der KI, die
andere Autos nur vor oder nur hinter sich betrachten soll. Der Patch `0017` in
`tools/recomp/patches/pcrecomp/` behebt ihn. Die Einzelheiten stehen in
`docs/recomp-build.md`.

Die C-Funktionen folgen deshalb der EXE, nicht dem erzeugten Code. Weichen beide ab,
entscheidet der Maschinencode des Originals.

## Tests

Vom Projektverzeichnis aus führt der erste Befehl die eigenständigen Tests aus.
Der zweite vergleicht zusätzlich jede Funktion mit ihrem erzeugten Zwilling.

```sh
python3 tests/math/check.py
python3 tests/math/check.py --lift
```

Die Tests brauchen Python 3 und Clang oder `CC=gcc`. Für `--lift` müssen außerdem
`external/flatout2-portmaster` und die Ausgabe von `tools/recomp/lift.sh` vorhanden sein.
[check.py](../tests/math/check.py) kopiert die erzeugten Funktionen anhand ihrer
Adressen in ein temporäres Verzeichnis und kompiliert sie mit den x87-Makros der
Recomp. Als Speicher des Spiels dienen die Konstanten und Tabellen aus der EXE.
[compare.c](../tests/math/compare.c) und die Dateien `compare_*.inc` übergeben die
Eingaben über die ursprünglichen Register und den Stack und vergleichen die Ergebnisse
bitweise: 10.000 reproduzierbare Eingabesätze, zusammen 840.029 Vergleiche. Dazu
kommen 70.000 Prüfungen der sieben Adapter auf Register, Flags, Stack und x87-Zustand.

Die Tests vergleichen endliche Eingaben mit der lokalen Recomp, nicht mit der
originalen Windows-EXE zur Laufzeit. Eine eingebundene Funktion muss sich deshalb
zusätzlich in einem Testrennen bewähren.
