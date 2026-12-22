import math


def segments_to_polygons(seg_pts):
    edges = [(seg_pts[k], seg_pts[k + 1]) for k in range(0, len(seg_pts) - 1, 2)]
    polys = []
    while edges:
        a, b = edges.pop(0)
        loop = [a, b]
        while loop[-1] != loop[0]:
            found = -1
            for idx, (u, v) in enumerate(edges):
                if abs(u[0] - loop[-1][0]) < 0.01 and abs(u[1] - loop[-1][1]) < 0.01:
                    loop.append(v)
                    found = idx
                    break
                if abs(v[0] - loop[-1][0]) < 0.01 and abs(v[1] - loop[-1][1]) < 0.01:
                    loop.append(u)
                    found = idx
                    break
            if found >= 0:
                edges.pop(found)
            else:
                break
        if len(loop) >= 4 and abs(loop[-1][0] - loop[0][0]) < 0.01 and abs(loop[-1][1] - loop[0][1]) < 0.01:
            polys.append(loop[:-1])
        else:
            for k in range(len(loop) - 1):
                p0, p1 = loop[k], loop[k + 1]
                dx, dy = p1[0] - p0[0], p1[1] - p0[1]
                d = math.hypot(dx, dy)
                if d > 0.01:
                    nx, ny = -dy / d, dx / d
                    polys.append([
                        (p0[0] - nx, p0[1] - ny),
                        (p1[0] - nx, p1[1] - ny),
                        (p1[0] + nx, p1[1] + ny),
                        (p0[0] + nx, p0[1] + ny),
                    ])
    return polys


def signed_area2(pts):
    return sum(
        pts[i][0] * pts[(i + 1) % len(pts)][1] - pts[(i + 1) % len(pts)][0] * pts[i][1]
        for i in range(len(pts))
    )


def point_in_poly_evenodd(px, py, poly):
    inside = False
    n = len(poly)
    for i in range(n):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % n]
        if ((y1 > py) != (y2 > py)) and (px < (x2 - x1) * (py - y1) / (y2 - y1 + 1e-12) + x1):
            inside = not inside
    return inside


def segs_strictly_intersect(a, b, c, d):
    def ccw(p1, p2, p3):
        return (p3[1] - p1[1]) * (p2[0] - p1[0]) - (p2[1] - p1[1]) * (p3[0] - p1[0])
    d1 = ccw(a, c, d)
    d2 = ccw(b, c, d)
    d3 = ccw(a, b, c)
    d4 = ccw(a, b, d)
    return ((d1 > 1e-4 and d2 < -1e-4) or (d1 < -1e-4 and d2 > 1e-4)) and \
           ((d3 > 1e-4 and d4 < -1e-4) or (d3 < -1e-4 and d4 > 1e-4))


def extrude_degenerate_line(pts):
    """Converts 2-point or collinear ConvexPolygonShape2D edges (XX Cave / Catacombs) into thin 3px slabs."""
    best_d = 0.0
    best_pair = None
    for i in range(len(pts)):
        for j in range(i + 1, len(pts)):
            d = math.hypot(pts[j][0] - pts[i][0], pts[j][1] - pts[i][1])
            if d > best_d:
                best_d = d
                best_pair = (pts[i], pts[j])
    if best_pair is None or best_d < 0.5:
        return []
    p0, p1 = best_pair
    nx = -(p1[1] - p0[1]) / best_d
    ny = (p1[0] - p0[0]) / best_d
    half_w = 1.5
    slab = [
        (int(round(p0[0] - nx * half_w)), int(round(p0[1] - ny * half_w))),
        (int(round(p1[0] - nx * half_w)), int(round(p1[1] - ny * half_w))),
        (int(round(p1[0] + nx * half_w)), int(round(p1[1] + ny * half_w))),
        (int(round(p0[0] + nx * half_w)), int(round(p0[1] + ny * half_w))),
    ]
    if signed_area2(slab) < 0:
        slab.reverse()
    return [slab] if abs(signed_area2(slab)) > 0 else []


def polygon_to_convex_parts(pts, verify_area=False):
    cleaned = []
    for p in pts:
        if not cleaned or (abs(p[0] - cleaned[-1][0]) > 0.01 or abs(p[1] - cleaned[-1][1]) > 0.01):
            cleaned.append((float(p[0]), float(p[1])))
    if len(cleaned) >= 2 and abs(cleaned[0][0] - cleaned[-1][0]) <= 0.01 and abs(cleaned[0][1] - cleaned[-1][1]) <= 0.01:
        cleaned.pop()
    if len(cleaned) < 2:
        return []
    if len(cleaned) == 2:
        return extrude_degenerate_line(cleaned)

    a2 = signed_area2(cleaned)
    if abs(a2) < 1e-2:
        return extrude_degenerate_line(cleaned)
    if a2 < 0:
        cleaned.reverse()

    def cross(a, b, c):
        return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])

    counts = {}
    for p in cleaned:
        key = (round(p[0], 2), round(p[1], 2))
        counts[key] = counts.get(key, 0) + 1
    has_dup = any(c > 1 for c in counts.values())

    if len(cleaned) <= 8 and not has_dup:
        is_conv = all(
            cross(cleaned[i], cleaned[(i + 1) % len(cleaned)], cleaned[(i + 2) % len(cleaned)]) >= -1e-4
            for i in range(len(cleaned))
        )
        if is_conv:
            return [[(int(round(x)), int(round(y))) for x, y in cleaned]]

    if has_dup:
        nudged = []
        n = len(cleaned)
        for i in range(n):
            p_prev = cleaned[(i - 1) % n]
            p_curr = cleaned[i]
            p_next = cleaned[(i + 1) % n]
            key = (round(p_curr[0], 2), round(p_curr[1], 2))
            if counts[key] > 1:
                dx1, dy1 = p_curr[0] - p_prev[0], p_curr[1] - p_prev[1]
                l1 = math.hypot(dx1, dy1) or 1.0
                dx2, dy2 = p_next[0] - p_curr[0], p_next[1] - p_curr[1]
                l2 = math.hypot(dx2, dy2) or 1.0
                nx = (-dy1 / l1) + (-dy2 / l2)
                ny = (dx1 / l1) + (dx2 / l2)
                nl = math.hypot(nx, ny)
                if nl < 1e-4:
                    nx, ny, nl = -dx1 / l1, -dy1 / l1, 1.0
                nudged.append((p_curr[0] + (nx / nl) * 0.05, p_curr[1] + (ny / nl) * 0.05))
            else:
                nudged.append(p_curr)
        cleaned = nudged

    orig_edges = [(cleaned[i], cleaned[(i + 1) % len(cleaned)]) for i in range(len(cleaned))]

    def pt_strictly_inside_or_on_diag(p, a, b, c):
        for q in (a, b, c):
            if abs(p[0] - q[0]) <= 0.005 and abs(p[1] - q[1]) <= 0.005:
                return False
        c1 = cross(a, b, p)
        c2 = cross(b, c, p)
        c3 = cross(c, a, p)
        if c1 > 1e-4 and c2 > 1e-4 and c3 > 1e-4:
            return True
        if abs(c3) <= 1e-3 and min(a[0], c[0]) - 0.005 <= p[0] <= max(a[0], c[0]) + 0.005 and \
           min(a[1], c[1]) - 0.005 <= p[1] <= max(a[1], c[1]) + 0.005:
            return True
        return False

    tris = []
    verts = list(cleaned)
    guard = len(verts) * 8
    while len(verts) > 3 and guard > 0:
        guard -= 1
        clipped = False
        n = len(verts)
        for i in range(n):
            a = verts[(i - 1) % n]
            b = verts[i]
            c = verts[(i + 1) % n]
            cr = cross(a, b, c)
            if abs(cr) <= 1e-3:
                verts.pop(i)
                clipped = True
                break
            if cr <= 1e-4:
                continue
            mx, my = (a[0] + b[0] + c[0]) / 3.0, (a[1] + b[1] + c[1]) / 3.0
            if not point_in_poly_evenodd(mx, my, cleaned):
                continue
            if any(pt_strictly_inside_or_on_diag(verts[j], a, b, c) for j in range(n)):
                continue
            if any(segs_strictly_intersect(a, c, e0, e1) for e0, e1 in orig_edges):
                continue
            tri = [
                (int(round(a[0])), int(round(a[1]))),
                (int(round(b[0])), int(round(b[1]))),
                (int(round(c[0])), int(round(c[1]))),
            ]
            if abs(signed_area2(tri)) > 0:
                tris.append(tri)
            verts.pop(i)
            clipped = True
            break
        if not clipped:
            break

    if len(verts) == 3:
        a, b, c = verts
        if abs(cross(a, b, c)) > 1e-2 and point_in_poly_evenodd((a[0] + b[0] + c[0]) / 3.0, (a[1] + b[1] + c[1]) / 3.0, cleaned):
            tri = [(int(round(p[0])), int(round(p[1]))) for p in verts]
            if abs(signed_area2(tri)) > 0:
                tris.append(tri)

    if verify_area:
        tri_area = sum(abs(signed_area2(t)) * 0.5 for t in tris)
        orig_area = abs(a2) * 0.5
        if abs(tri_area - orig_area) > max(16.0, orig_area * 0.03):
            print(f"  [WARN] Triangulation area delta: orig={orig_area:.1f} vs tris={tri_area:.1f} ({len(cleaned)} verts)")

    return tris