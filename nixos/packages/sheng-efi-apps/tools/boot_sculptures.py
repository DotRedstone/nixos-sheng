"""引导画面的正交投影。构建时剔除背面、计算光照并投影成整数凸多边形。"""
import math

from PIL import ImageColor


def rotate_y(point, angle):
    x, y, z = point
    c, s = math.cos(angle), math.sin(angle)
    return x * c + z * s, y, -x * s + z * c


def stack():
    # 每一层均有贯通的方孔、圆角和可见的切面。
    def loop(radius, height, twist):
        points = []
        corner = radius * 0.18
        for j, (sx, sz) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
            for k in range(5):
                angle = (j + k / 4) * math.pi / 2
                x = sx * (radius - corner) + corner * math.cos(angle)
                z = sz * (radius - corner) + corner * math.sin(angle)
                points.append(rotate_y((x, height, z), twist))
        return points

    faces = []
    for layer in range(9):
        y = layer * 0.185
        angle = math.radians(-27 + layer * 8)
        outer = loop(1, y, angle)
        inner = loop(0.47, y, angle)
        under = loop(1, y - 0.083, angle)
        well = loop(0.47, y - 0.083, angle)
        for i in range(len(outer)):
            j = (i + 1) % len(outer)
            faces.extend([
                ([outer[j], outer[i], inner[i], inner[j]], 0.68 + 0.31 * layer / 8),
                ([outer[i], outer[j], under[j], under[i]], 0.76),
                ([inner[j], inner[i], well[i], well[j]], 0.53),
            ])
    return faces


def aperture():
    # 一圈独立的弧形切片围出开口，端面与外壳共用同一光源。
    def point(t, a):
        r = 0.96 + 0.345 * math.cos(a)
        return rotate_y((r * math.cos(t), r * math.sin(t), 0.36 * math.sin(a)),
                        math.radians(-28))

    faces = []
    for sector in range(26):
        t0 = math.tau * sector / 26
        t1 = t0 + math.tau * 0.81 / 26
        for k in range(24):
            a, b = math.tau * k / 24, math.tau * (k + 1) / 24
            faces.append(([point(t0, a), point(t1, a), point(t1, b), point(t0, b)], 1.0))
        faces.append(([point(t0, math.tau * k / 24) for k in range(24)], 0.65))
        faces.append(([point(t1, math.tau * k / 24) for k in reversed(range(24))], 0.65))
    return faces


def projection(faces, tilt, stops, layer_faces=None):
    c, s = math.cos(tilt), math.sin(tilt)
    projected = []
    for index, (face, material) in enumerate(faces):
        points = [(x, y*c - z*s, y*s + z*c) for x, y, z in face]
        a, b, d = points[:3]
        u, v = [b[i]-a[i] for i in range(3)], [d[i]-a[i] for i in range(3)]
        nx, ny, nz = (u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0])
        length = math.sqrt(nx*nx + ny*ny + nz*nz)
        if nz <= 1e-8 or length == 0:
            continue
        diffuse = (-0.43*nx + 0.80*ny + 0.41*nz) / length
        tone = round(31 * min(1, max(0, (0.31 + 0.70 * diffuse) * material)))
        layer = index // layer_faces if layer_faces else 0
        projected.append(((layer, sum(p[2] for p in points)/len(points)), tone,
                          [(x, -y) for x, y, z in points]))
    xmin = min(x for _, _, pts in projected for x, y in pts)
    xmax = max(x for _, _, pts in projected for x, y in pts)
    ymin = min(y for _, _, pts in projected for x, y in pts)
    ymax = max(y for _, _, pts in projected for x, y in pts)
    scale = 990 / max(xmax-xmin, ymax-ymin)
    palette = []
    for t in range(32):
        pos = t * (len(stops)-1) / 31
        j = min(int(pos), len(stops)-2)
        left, right = map(ImageColor.getrgb, stops[j:j+2])
        palette.append(tuple(round(a+(b-a)*(pos-j)) for a, b in zip(left, right)))
    polygons = [(tone, [(round(500+(x-(xmin+xmax)/2)*scale),
                         round(500+(y-(ymin+ymax)/2)*scale)) for x,y in pts])
                for _, tone, pts in sorted(projected, key=lambda p: p[0])]
    return palette, polygons


def sculptures():
    return {
        "STACK": projection(stack(), math.radians(33), ["#143c3a", "#31866f", "#a3dca7", "#e4f8ac"], layer_faces=60),
        "APERTURE": projection(aperture(), math.radians(10), ["#5f3637", "#bf6552", "#f7b182", "#ffefd2"]),
    }


def header():
    lines = ["typedef struct { UINT16 x, y; } SHENG_ART_POINT;",
             "typedef struct { UINT16 start; UINT8 count, tone; } SHENG_ART_FACE;"]
    for name, (palette, faces) in sculptures().items():
        points = []
        records = []
        for tone, polygon in faces:
            records.append((len(points), len(polygon), tone))
            points.extend(polygon)
        assert len(points) < 65536
        assert all(3 <= n <= 32 for _, n, _ in records)
        for typ, suffix, values in [("UINT8", "RGB", palette),
                                     ("SHENG_ART_POINT", "POINTS", points),
                                     ("SHENG_ART_FACE", "FACES", records)]:
            shape = "[][3]" if suffix == "RGB" else "[]"
            lines.append(f"static const {typ} SHENG_{name}_{suffix}{shape} = {{")
            lines.extend("    {" + ", ".join(map(str, row)) + "}," for row in values)
            lines.append("};")
    return lines
