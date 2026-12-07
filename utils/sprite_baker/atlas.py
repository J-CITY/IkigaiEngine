"""Pixel coordinates use the upper left corner of the original render and atlas."""
from dataclasses import dataclass, field
import hashlib
import math

from PIL import Image


SURFACE_MAPS = ("albedo", "normal", "orm", "selfShadow")


def channels(frame):
    return ("image", *(key for key in SURFACE_MAPS if key in frame))


@dataclass
class Region:
    image: str
    crop: tuple
    page: int = 0
    x: int = 0
    y: int = 0

    @property
    def width(self):
        return self.crop[2] - self.crop[0]

    @property
    def height(self):
        return self.crop[3] - self.crop[1]


@dataclass
class Page:
    width: int = 0
    height: int = 0
    regions: list[Region] = field(default_factory=list)


@dataclass
class Shelf:
    page: int
    top: int
    height: int
    used: int = 0


def grid_layout(frames, size, limit):
    width, height = size
    max_columns, max_rows = limit // width, limit // height
    count = len(frames)
    if count > max_columns * max_rows:
        raise ValueError(f"Grid of {count} frames exceeds {limit}px. Increase maxSize or use packed output.")
    columns = min(max_columns, count, max(math.ceil(count / max_rows), math.ceil(math.sqrt(count))))
    rows = math.ceil(count / columns)
    page = Page(columns * width, rows * height)
    for index, frame in enumerate(frames):
        page.regions.append(Region(frame["image"], (0, 0, width, height),
                                   x=index % columns * width, y=index // columns * height))
    return [page], page.regions, [columns, rows]


def packed_layout(frames, cache, recipe):
    regions = []
    unique = []
    seen = {}
    for frame in frames:
        bounds = []
        digest = hashlib.sha256()
        for channel in channels(frame):
            with Image.open(cache / frame[channel]) as image:
                crop = (0, 0, *image.size)
                if recipe.trim and channel != "selfShadow":
                    box = image.getchannel("A").getbbox()
                    if box:
                        bounds.append(box)
                if recipe.deduplicate:
                    digest.update(image.tobytes())
        if recipe.trim:
            crop = (0, 0, 1, 1)
            if bounds:
                left, top, right, bottom = zip(*bounds)
                crop = min(left), min(top), max(right), max(bottom)
        key = digest.digest()
        if recipe.deduplicate and key in seen:
            regions.append(seen[key])
            continue
        region = Region(frame["image"], crop)
        if recipe.deduplicate:
            seen[key] = region
        unique.append(region)
        regions.append(region)

    # Height-sorted shelves, without rotation. Keep the original timeline order in regions.
    padding, limit = recipe.padding, recipe.max_size
    pages = [Page()]
    shelves = []
    for region in sorted(unique, key=lambda item: (-item.height, -item.width, item.image)):
        width = region.width + 2 * padding
        height = region.height + 2 * padding
        if max(width, height) > limit:
            raise ValueError(f"{region.image} with padding exceeds maxSize={limit}")
        for shelf in shelves:
            if shelf.height >= height and shelf.used + width <= limit:
                break
        else:
            if pages[-1].height + height > limit:
                pages.append(Page())
            page = pages[-1]
            shelf = Shelf(len(pages) - 1, page.height, height)
            shelves.append(shelf)
            page.height += height
        region.page = shelf.page
        region.x = shelf.used + padding
        region.y = shelf.top + padding
        shelf.used += width
        page = pages[region.page]
        page.width = max(page.width, shelf.used)
        page.regions.append(region)
    return pages, regions


def paste(canvas, tile, x, y, padding):
    canvas.paste(tile, (x, y))
    if not padding:
        return
    width, height = tile.size
    horizontal = [(-padding, padding, 0, 1), (0, width, 0, width), (width, padding, width - 1, width)]
    vertical = [(-padding, padding, 0, 1), (0, height, 0, height), (height, padding, height - 1, height)]
    for dx, w, left, right in horizontal:
        for dy, h, top, bottom in vertical:
            if dx or dy:
                edge = tile.crop((left, top, right, bottom))
                canvas.paste(edge.resize((w, h), Image.Resampling.NEAREST), (x + dx, y + dy))


def bleed_edges(tile):
    # Bilinear samples just outside the silhouette need valid RGB, especially
    # for encoded normals. Keep the source alpha and all covered pixels intact.
    alpha = tile.getchannel("A")
    mask = alpha.point(lambda a: 255 if a else 0)
    result = Image.new("RGBA", tile.size)
    for dx, dy in ((1, 1), (-1, 1), (1, -1), (-1, -1), (1, 0), (-1, 0), (0, 1), (0, -1)):
        result.paste(tile, (dx, dy), mask)
    result.paste(tile, (0, 0), mask)
    result.putalpha(alpha)
    return result


def render_page(page, cache, padding, premultiply, sources=None, packed_data=False):
    canvas = Image.new("RGBA", (page.width, page.height))
    for region in page.regions:
        filename = sources[region.image] if sources else region.image
        with Image.open(cache / filename) as image:
            tile = image.crop(region.crop)
            paste(canvas, bleed_edges(tile) if sources and not packed_data else tile, region.x, region.y, padding)
    if premultiply:
        # PNG stores these bytes verbatim. Spine's atlas marks the page as PMA.
        return Image.merge("RGBA", canvas.convert("RGBa").split())
    return canvas
