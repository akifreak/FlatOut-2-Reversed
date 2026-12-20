# Lesbarer Spielcode

Hier stehen 74 Funktionen von FlatOut 2, von Hand in C11 nachgebaut: die 3D-Mathematik
unter [math/](math/), die Physik starrer Körper unter [physics/](physics/) und das Rad
unter [vehicle/](vehicle/). Jede Funktion liefert für dieselben Eingaben bitgenau
dasselbe Ergebnis wie der automatisch erzeugte Code aus `build/gen/`. Die Tests prüfen
das. Alle 74 Funktionen ersetzen im Spiel ihren erzeugten Zwilling.
Der erzeugte Code dient als Referenz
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
| [triangles.c](physics/triangles.c) | 8 | `0x0056CE10`–`0x0056D490` | Gepackte Dreiecke eines Kollisionsnetzes entpacken |
| [sweep.c](physics/sweep.c) | 8 | `0x0056D6D0`–`0x0056F060` | Sortierte Listen, um nahe Objekte schnell zu finden |
| [solver.c](physics/solver.c) | 8 | `0x005720A0`–`0x00572E60` | Gleichungssystem des Lösers und seine Hilfsrechnungen |
| [wheel.c](vehicle/wheel.c) | 4 | `0x0044D940`–`0x0044DFA0` | Rad: einrichten, zurücksetzen, drehen, Schwerkraft |

[handling.h](vehicle/handling.h) beschreibt außerdem die Fahrzeugwerte, die das Spiel
aus den Handling-Dateien liest. Felder, deren Bedeutung noch unklar ist, heißen
`unknown_` mit ihrem Abstand vom Anfang der Struktur.

## Im Spiel eingebunden

Linux und Windows binden die 74 Funktionen aus
[readable_targets.sh](../tools/recomp/readable_targets.sh) ein. Die Adapter in
[rotation_guest.c](../tools/recomp/rotation_guest.c),
[matrix_guest.c](../tools/recomp/matrix_guest.c),
[physics_guest.c](../tools/recomp/physics_guest.c),
[pose_guest.c](../tools/recomp/pose_guest.c),
[solver_guest.c](../tools/recomp/solver_guest.c),
[sweep_guest.c](../tools/recomp/sweep_guest.c),
[triangle_guest.c](../tools/recomp/triangle_guest.c) und
[constraint_guest.c](../tools/recomp/constraint_guest.c) übernehmen die Register des Spiels,
rufen die C-Funktion auf und stellen den erwarteten Zustand beim Rücksprung her.

Der Linker leitet mit `--wrap` nur externe Verweise um. Aufrufe innerhalb derselben
C-Datei könnten sonst beim erzeugten Code bleiben. Deshalb entfernt
[readable_guest.py](../tools/recomp/readable_guest.py) die ersetzten Definitionen
vor dem Kompilieren aus Arbeitskopien unter `guest-obj/readable/`. Die Tests
verwenden weiter die vollständigen Dateien aus `build/gen/`.

| Adresse | C-Funktion |
| --- | --- |
| `0x0044D940`, `0x0044DB20` | `fo2_wheel_setup`, `fo2_wheel_update_rotation` |
| `0x0044DBF0`, `0x0044DFA0` | `fo2_wheel_reset`, `fo2_wheel_apply_gravity` |
| `0x00529F30` | `fo2_multiply_matrix_buffered` |
| `0x0052A170` | `fo2_quat_to_matrix` |
| `0x0052A250` | `fo2_multiply_matrix_in_place` |
| `0x0052A300`, `0x0052A330` | `fo2_invert_affine_in_place`, `fo2_invert_affine` |
| `0x0052A4B0` | `fo2_orthonormalize_matrix` |
| `0x0052A5E0`, `0x0052A630`, `0x0052A680` | `fo2_rotation_x`, `_y`, `_z` |
| `0x0052A6D0` | `fo2_euler_to_matrix` |
| `0x0052A790` | `fo2_axis_angle_to_matrix` |
| `0x0052A850` | `fo2_relative_transform` |
| `0x0052A920` | `fo2_multiply_matrix` |
| `0x0052A9E0`, `0x0052AA70` | `fo2_multiply_affine_in_place`, `fo2_multiply_affine` |
| `0x0052AB10`, `0x0052AB80` | `fo2_multiply_basis_in_place`, `fo2_multiply_basis` |
| `0x0052AC00`, `0x0052AC80` | `fo2_multiply_basis_transpose_right`, `fo2_multiply_basis_transpose_left` |
| `0x0052AD00`, `0x0052AE30` | `fo2_matrix_to_quat`, `fo2_axis_angle_to_quat` |
| `0x0052AEA0` | `fo2_quat_slerp_with_asin` |
| `0x00564240` | `fo2_body_init` |
| `0x005643B0` | `fo2_body_reset_motion` |
| `0x00564410`, `0x00564640` | `fo2_body_prepare_step`, `fo2_body_integrate_limits` |
| `0x00564A20`, `0x00564A60` | `fo2_body_rebuild_joint_chain`, `fo2_body_remove_joint_link` |
| `0x00564AA0` | `fo2_body_detach_contacts` |
| `0x00564B40` | `fo2_plane_space` |
| `0x00564CC0` | `fo2_anchor_constraints` |
| `0x00564ED0` | `fo2_joint_axis_angle` |
| `0x00564F40`, `0x005650C0` | `fo2_joint_local_anchors`, `fo2_joint_local_axes` |
| `0x00565220` | `fo2_joint_init` |
| `0x00565250` | `fo2_hinge_init` |
| `0x00565270`, `0x00565280` | `fo2_hinge_set_anchor`, `fo2_hinge_set_axis` |
| `0x005653F0` | `fo2_hinge_store_relative_rotation` |
| `0x00565530` | `fo2_measure_hinge` |
| `0x005657C0` | `fo2_hinge_align_rows` und die Adapter für Anker, Ebene und Motor |
| `0x0056AA90` | `fo2_body_set_inertia` |
| `0x0056CE10`, `0x0056CFA0` | `fo2_triangles_wide_each`, `fo2_triangles_wide` |
| `0x0056D120`, `0x0056D1C0` | `fo2_triangles_byte_each`, `fo2_triangles_byte` |
| `0x0056D250`, `0x0056D330` | `fo2_triangles_11bit`, `fo2_triangles_5bit` |
| `0x0056D3D0`, `0x0056D490` | `fo2_unpack_triangle_blocks`, `fo2_unpack_triangle_block` |
| `0x0056D6D0` | `fo2_transform_bounds` |
| `0x0056D830` | `fo2_test_box_axes` |
| `0x0056DD90` | `fo2_limit_motor_init` |
| `0x0056DDD0` | `fo2_limit_motor_test` |
| `0x0056DE30` | `fo2_build_motor_row` |
| `0x0056E180`, `0x0056E210` | `fo2_sweep_init_rounded`, `fo2_sweep_reset_rounded` |
| `0x0056E2F0` | `fo2_sweep_region`, `sweep_collect` |
| `0x0056E480`, `0x0056E4E0` | `sweep_find`, `fo2_sweep_marker_index` |
| `0x0056EFB0`, `0x0056F060` | `sweep_insert`, `sweep_remove` |
| `0x005720A0`, `0x00572250` | `fo2_set_constraint_matrix`, `fo2_add_constraint_matrix` |
| `0x00572420`, `0x005725B0` | `fo2_constraint_rhs`, `fo2_constraint_rhs_pair` |
| `0x00572850` | `fo2_apply_constraint_impulse` |
| `0x00572CE0` | `fo2_subtract_gyroscopic_torque` |
| `0x00572DA0`, `0x00572E60` | `fo2_apply_inverse_mass`, `fo2_apply_scaled_inverse_mass` |

## Die Dreiecke der Strecke

Die Kollision gegen Strecke und feste Objekte liest Dreiecke aus einem gepackten
Netz. Jeder Block von Dreiecken steht in einem von sechs Formaten.
[triangles.c](physics/triangles.c) entpackt sie in Datensätze zu 16 Byte: drei
kleine Kennwerte und drei Eckpunkte. Ein Eckpunkt ist eine Adresse, nämlich
die Basis der Eckpunkte plus zweimal sein Index. Die Formate 0 und 1 speichern
Indizes mit 19 Bit. Die Formate 2 bis 5 zählen ab dem ersten Eckpunkt des Blocks
und kommen mit 8, 11 oder 5 bis 6 Bit aus, also mit 3 bis 5 Byte pro Dreieck.
Ein Block besteht aus zwei Wörtern: Format und Lage der gepackten Bytes, dann
Anzahl, Kennwert und erster Eckpunkt. `fo2_unpack_triangle_blocks` entpackt eine
Folge von Blöcken, bis eine Höchstzahl an Dreiecken erreicht ist.
Was die drei Kennwerte bedeuten, ist noch offen. Sie heißen deshalb `unknown_00`
bis `unknown_02`. In einem Testrennen rufen die Kollisionsabfragen die sechs
Entpacker zusammen etwa 4 Millionen Mal auf.

## Das Gleichungssystem der Gelenke

Der Löser `0x00572FB0` hält die Gelenke zwischen zwei Körpern zusammen. Jede
Bedingung eines Gelenks ist eine Zeile J mit sechs Zahlen: drei für die Bewegung,
drei für die Drehung. [solver.c](physics/solver.c) baut daraus das
Gleichungssystem A·λ = b. `fo2_set_constraint_matrix` und
`fo2_add_constraint_matrix` füllen die Matrix A mit Skalarprodukten der Zeilen,
erst für den einen, dann für den anderen Körper. Beim Addieren schreibt das Spiel
zuerst die obere Hälfte und dann die untere. Auf der Diagonale sind das dieselbe
Zelle, also kommt dort der Wert zweimal hinzu. Ob das Absicht ist, ist offen. Der
C-Code macht es genauso. `fo2_constraint_rhs` und `fo2_constraint_rhs_pair`
berechnen die rechte Seite b aus einem Sollwert und den aktuellen Geschwindigkeiten.
Ist λ gelöst, addiert `fo2_apply_constraint_impulse` die Kraft Jᵀ·λ auf Kraft und
Drehmoment eines Körpers. Das Spiel rechnet die Summe in einer Schleife, die je
vier Zeilen auf einmal nimmt. Dabei rundet es manche Zwischenwerte auf float und
andere nicht, je nachdem, ob sie im Register bleiben. Der C-Code folgt diesem
Muster Schritt für Schritt, sonst wären die Ergebnisse nicht bitgenau.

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

Mit `--linked` prüft der Test über `nm`, ob jede ausgewählte Funktion im fertigen
Programm nur noch als Adapter vorliegt. Dafür braucht er Builds mit Symboltabelle.

```sh
python3 tests/math/check.py --lift --linked build/fo2.x86_64 --linked build/win64/FlatOut2/FlatOut2.exe
```

Die Option `--sanitize` schaltet AddressSanitizer und UndefinedBehaviorSanitizer
auch für die Adapter und den erzeugten Vergleichscode ein.

```sh
python3 tests/math/check.py --lift --sanitize
```

Die Tests brauchen Python 3 und Clang oder `CC=gcc`. Für `--lift` müssen außerdem
`external/flatout2-portmaster` und die Ausgabe von `tools/recomp/lift.sh` vorhanden sein.
[check.py](../tests/math/check.py) kopiert die erzeugten Funktionen anhand ihrer
Adressen in ein temporäres Verzeichnis und kompiliert sie mit den x87-Makros der
Recomp. Als Speicher des Spiels dienen die Konstanten und Tabellen aus der EXE.
[compare.c](../tests/math/compare.c) und die Dateien `compare_*.inc` übergeben die
Eingaben über die ursprünglichen Register und den Stack und vergleichen die Ergebnisse
bitweise: 10.000 reproduzierbare Eingabesätze, zusammen 1.000.008 Vergleiche. Dazu
kommen 927.500 Prüfungen der 74 Adapter auf Register, Flags, Stack und x87-Zustand.

Die Tests vergleichen endliche Eingaben mit der lokalen Recomp, nicht mit der
originalen Windows-EXE zur Laufzeit. Eine eingebundene Funktion muss sich deshalb
zusätzlich in einem Testrennen bewähren.
