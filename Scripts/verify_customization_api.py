"""Headless verification for UCharacterCustomizationComponent (A2-A5, B1-B6, D2, D5, E3, F1-F2, G2, I3)."""
import json
import math
import os
from pathlib import Path
import unreal


GROOM_COLOR_PARAMS = ("hairMelanin", "hairRedness", "WhiteAmount")
EYEBROW_OVERLAY_PARAMS = ("EyebrowsMelanin", "EyebrowsRedness", "EyebrowsWhiteAmount")
OVERRIDE_FIELDS = ("override_facial_hair_color", "override_eyebrow_color", "override_right_eye_color")
EYE_TINT = "Sclera Color Multiply"
EYE_DETAIL_SCALARS = {
    "iris_size": "Cornea Size",
    "iris_scale": "Iris Scale",
    "pupil_dilation": "Pupil Dilation",
    "iris_saturation": "Iris Global Saturation",
    "sclera_redness": "Sclera Irritation Area Size",
    "sclera_veins": "Sclera Irritation Veins Opacity",
    "cloudiness": "Cloudy Eye Intensity",
}


def assert_eq(actual, expected, msg):
    if actual != expected:
        raise AssertionError(f"{msg}: expected {expected!r}, got {actual!r}")


def assert_close(actual, expected, tol, msg):
    if not math.isclose(actual, expected, rel_tol=0.0, abs_tol=tol):
        raise AssertionError(f"{msg}: expected {expected} +/- {tol}, got {actual}")


def assert_mask_texture(texture):
    assert isinstance(texture, unreal.Texture2D)
    assert_eq(texture.blueprint_get_size_x(), 256, "Mask width")
    assert_eq(texture.blueprint_get_size_y(), 256, "Mask height")
    assert not texture.get_editor_property("srgb")


def get_mid_scalar(mesh_comp, slot_idx, param_name):
    mat = mesh_comp.get_material(slot_idx)
    assert isinstance(mat, unreal.MaterialInstanceDynamic), f"Slot {slot_idx} is not MID: {mat}"
    return mat.get_scalar_parameter_value(param_name)


def assert_mid_scalars(mesh_comp, slot, params, values):
    for param, value in zip(params, values):
        assert_close(get_mid_scalar(mesh_comp, slot, param), value, 1e-4,
                     f"{mesh_comp.get_name()}[{slot}] {param}")


def assert_eye_color(face_mesh, slot, hue, value):
    assert_mid_scalars(face_mesh, slot, (
        "Iris Primary Color Hue", "Iris Primary Color Value",
        "Iris Secondary Color Hue", "Iris Secondary Color Value",
    ), (hue, value, min(hue + 0.04, 1.0), value * 0.85))


def verify_color_customization(comp, char, face_mesh, head_slot):
    assert comp.apply_preset("tor"), "Tor fixture needs scalp hair, beard, mustache and eyebrows"
    grooms = {c.get_name(): c for c in char.get_components_by_class(unreal.GroomComponent)}
    hair, beard, mustache, eyebrows, lashes = [
        grooms[f"Customization{name}Groom"] for name in ("Hair", "Beard", "Mustache", "Eyebrows", "Eyelashes")
    ]
    tracked_slots = [(groom, 0) for groom in (hair, beard, mustache, eyebrows, lashes)] + [(face_mesh, head_slot)]
    original_mids = [mesh.get_material(slot) for mesh, slot in tracked_slots]

    def set_scalar(key, value):
        assert comp.set_scalar_parameter(key, value), f"Registry rejected {key}"

    def assert_hair_colors(head_color, facial_color, eyebrow_color):
        for groom, color in ((hair, head_color), (beard, facial_color),
                             (mustache, facial_color), (eyebrows, eyebrow_color),
                             (lashes, (max(head_color[0], 0.72), head_color[1], 0.0))):
            assert_mid_scalars(groom, 0, GROOM_COLOR_PARAMS, color)
        assert_mid_scalars(face_mesh, head_slot, ("HairMelanin", "HairRedness", "HairWhiteAmount"), head_color)
        assert_mid_scalars(face_mesh, head_slot, EYEBROW_OVERLAY_PARAMS, eyebrow_color)

    head_color = (0.22, 0.37, 0.19)
    facial_color = (0.67, 0.82, 0.74)
    eyebrow_color = (0.15, 0.12, 0.33)
    for prefix, values in (("hair", head_color), ("facial_hair", facial_color), ("eyebrows", eyebrow_color)):
        for suffix, value in zip(("melanin", "redness", "white"), values):
            set_scalar(f"{prefix}_{suffix}", value)
    linked_brows = (0.46, *head_color[1:])
    assert_hair_colors(head_color, head_color, linked_brows)
    comp.set_facial_hair_color_override_enabled(True)
    assert_hair_colors(head_color, facial_color, linked_brows)
    comp.set_eyebrow_color_override_enabled(True)
    assert_hair_colors(head_color, facial_color, eyebrow_color)

    lib = unreal.MaterialEditingLibrary
    materials = face_mesh.get_skeletal_mesh_asset().materials
    eye_slots = {
        side: next(i for i, slot in enumerate(materials)
                   if str(slot.material_slot_name) == f"eye{side.title()}_shader_shader")
        for side in ("left", "right")
    }
    clear_eye_mids = {side: face_mesh.get_material(slot) for side, slot in eye_slots.items()}
    tint_defaults = {}
    cloudy_mids = {}

    def material_objects():
        owners = (face_mesh, comp.get_body_mesh(), hair, beard, mustache, eyebrows, lashes)
        return {obj.get_path_name() for obj in unreal.ObjectIterator(unreal.MaterialInstanceDynamic)
                if obj.get_outer() in owners}

    initial_material_objects = material_objects()
    for side, slot in eye_slots.items():
        parent = materials[slot].material_interface
        assert_eq(parent.get_base_material().get_name(), "M_eye_eyeball_unified", f"{side} eye base")
        assert_eq(clear_eye_mids[side].get_editor_property("parent"), parent, f"{side} clear eye parent")
        assert not lib.get_material_instance_static_switch_parameter_value(parent, "Use Cloudy Eye")
        assert lib.get_material_instance_static_switch_parameter_value(parent, "Use Sclera Irritation")
        assert set(EYE_DETAIL_SCALARS.values()) <= {str(p) for p in lib.get_scalar_parameter_names(parent)}
        assert EYE_TINT in {str(p) for p in lib.get_vector_parameter_names(parent)}
        tint_defaults[side] = lib.get_material_instance_vector_parameter_value(parent, EYE_TINT)
        for suffix, param in EYE_DETAIL_SCALARS.items():
            default = 0.0 if suffix == "cloudiness" else lib.get_material_instance_scalar_parameter_value(parent, param)
            assert_mid_scalars(face_mesh, slot, (param,), (default,))

    def assert_tint(side, yellowing):
        tint = face_mesh.get_material(eye_slots[side]).get_vector_parameter_value(EYE_TINT)
        default = tint_defaults[side]
        for channel, expected in (("r", default.r), ("g", default.g * (1.0 - 0.08 * yellowing)),
                                  ("b", default.b * (1.0 - 0.30 * yellowing)), ("a", default.a)):
            assert_close(getattr(tint, channel), expected, 1e-4, f"{side} sclera tint channel {channel}")

    for side in eye_slots:
        assert_tint(side, 0.0)
    set_scalar("eye_hue", 0.23)
    set_scalar("eye_value", 0.49)
    for slot in eye_slots.values():
        assert_eye_color(face_mesh, slot, 0.23, 0.49)
    assert comp.set_right_eye_color(0.98, 0.26), "Right-eye color helper failed"
    assert_eye_color(face_mesh, eye_slots["left"], 0.23, 0.49)
    assert_eye_color(face_mesh, eye_slots["right"], 0.98, 0.26)
    comp.set_right_eye_color_override_enabled(False)
    assert_eye_color(face_mesh, eye_slots["right"], 0.23, 0.49)
    comp.set_right_eye_color_override_enabled(True)
    assert_eye_color(face_mesh, eye_slots["right"], 0.98, 0.26)

    eye_values = {
        "left": (0.152, 0.86, 0.72, 0.4, 0.44, 0.65, 1.3),
        "right": (0.179, 1.14, 1.18, 1.2, 0.09, 0.27, 0.62),
    }
    yellowing = {"left": 0.8, "right": 0.25}
    for side, slot in eye_slots.items():
        for suffix, value in zip(EYE_DETAIL_SCALARS, eye_values[side]):
            set_scalar(f"eye_{side}_{suffix}", value)
        set_scalar(f"eye_{side}_sclera_yellowing", yellowing[side])
        cloudy_mids[side] = face_mesh.get_material(slot)
        cloudy_parent = cloudy_mids[side].get_editor_property("parent")
        assert lib.get_material_instance_static_switch_parameter_value(cloudy_parent, "Use Cloudy Eye")
        assert_eq(cloudy_parent.get_editor_property("parent"), materials[slot].material_interface,
                  f"{side} cloudy material inherits the correct eye")
        if side == "left":
            assert_eq(face_mesh.get_material(eye_slots["right"]), clear_eye_mids["right"], "One-eye cloudiness")

    for step in range(5):
        set_scalar("facial_hair_white", 0.41 + step * 0.07)
        set_scalar("eyebrows_melanin", 0.11 + step * 0.03)
        set_scalar("eye_right_hue", 0.52 + step * 0.02)
        for side, slot in eye_slots.items():
            set_scalar(f"eye_{side}_cloudiness", 0.0)
            assert_eq(face_mesh.get_material(slot), clear_eye_mids[side], f"{side} clear MID reuse")
            set_scalar(f"eye_{side}_cloudiness", 0.4 + step * 0.1)
            assert_eq(face_mesh.get_material(slot), cloudy_mids[side], f"{side} cloudy MID reuse")

    set_scalar("facial_hair_white", facial_color[2])
    set_scalar("eyebrows_melanin", eyebrow_color[0])
    set_scalar("eye_right_hue", 0.98)
    for side, values in eye_values.items():
        set_scalar(f"eye_{side}_cloudiness", values[-1])
    for (mesh, slot), mid in zip(tracked_slots, original_mids):
        assert_eq(mesh.get_material(slot), mid, f"{mesh.get_name()} MID reuse")
    assert_eq(material_objects(), initial_material_objects, "Color sliders must allocate zero new MIDs")

    def assert_overrides():
        assert_hair_colors(head_color, facial_color, eyebrow_color)
        assert_eye_color(face_mesh, eye_slots["left"], 0.23, 0.49)
        assert_eye_color(face_mesh, eye_slots["right"], 0.98, 0.26)
        for side, slot in eye_slots.items():
            assert_mid_scalars(face_mesh, slot, EYE_DETAIL_SCALARS.values(), eye_values[side])
            assert_tint(side, yellowing[side])

    assert_overrides()
    snapshot = comp.export_state_to_json()
    for field in OVERRIDE_FIELDS:
        assert_eq(json.loads(snapshot)[field], True, field)
    comp.set_facial_hair_color_override_enabled(False)
    comp.set_eyebrow_color_override_enabled(False)
    assert_hair_colors(head_color, head_color, linked_brows)
    assert comp.import_state_from_json(snapshot), "Import enabled color overrides"
    assert_eq(comp.export_state_to_json(), snapshot, "E3/F1 export-import-export")
    assert_overrides()
    return eye_slots


def verify_partial_customization(comp):
    sections = unreal.CustomizationSection
    face, body, style = sections.FACE, sections.BODY, sections.HAIR_AND_STYLE
    parameters = {str(p.id): p for p in comp.get_all_parameters()}

    def export(section):
        return comp.export_section_to_json(section)

    def reset_scalar(key):
        assert_close(comp.get_scalar_parameter(key), parameters[key].default_value, 1e-5, key)

    assert comp.apply_preset("maura")
    assert comp.set_scalar_parameter("eyes_spacing", 0.4)
    assert comp.set_scalar_parameter("nose_width", 0.4)
    assert comp.reset_region("FaceEyes")
    reset_scalar("eyes_spacing")
    assert_close(comp.get_scalar_parameter("nose_width"), 0.4, 1e-5, "FaceEyes leaves nose")
    assert comp.reset_region("nose")
    reset_scalar("nose_width")
    original = comp.export_state_to_json()
    assert not comp.reset_region("unknown_region")
    assert_eq(comp.export_state_to_json(), original, "Unknown region is atomic")

    assert comp.set_scalar_parameter("jaw", 0.4)
    assert comp.set_scalar_parameter("eye_right_cloudiness", 0.4)
    assert comp.set_right_eye_color(0.14, 0.52)
    untouched = export(body), export(style), comp.get_gender()
    comp.reset_face()
    assert_eq((export(body), export(style), comp.get_gender()), untouched, "ResetFace isolation")
    reset_face = json.loads(export(face))
    assert_eq(reset_face["face_bases"], {"lark": 1.0}, "Female default face")
    assert_eq(reset_face["override_right_eye_color"], False, "ResetFace right iris override")
    for key in reset_face["scalars"]:
        reset_scalar(key)

    assert comp.apply_preset("maura")
    assert comp.set_right_eye_color(0.32, 0.51)
    untouched = export(face), export(style)
    comp.reset_body()
    assert_eq((export(face), export(style)), untouched, "ResetBody isolation")
    assert_eq(comp.get_gender(), unreal.CharacterGender.FEMALE, "ResetBody preserves female")
    assert_close(comp.get_scalar_parameter("body_sex"), -0.90, 1e-5, "Female default body_sex")
    for key in json.loads(export(body))["scalars"].keys() - {"body_sex"}:
        reset_scalar(key)

    assert comp.set_scalar_parameter("jaw", 0.4)
    untouched = export(body), export(style), comp.get_gender()
    assert comp.apply_face_preset("oswin")
    assert_eq((export(body), export(style), comp.get_gender()), untouched, "Face preset isolation")
    assert_eq(json.loads(export(face))["face_bases"], {"ash": 1.0}, "Face preset bases")
    assert_close(comp.get_scalar_parameter("forehead"), 0.25, 1e-5, "Face preset morph")
    assert_close(comp.get_scalar_parameter("eye_hue"), 0.20, 1e-5, "Face preset iris")
    reset_scalar("jaw")
    assert_eq(json.loads(export(face))["override_right_eye_color"], False, "Face preset clears right iris override")

    assert comp.set_scalar_parameter("waist", 0.4)
    untouched = export(face), export(style)
    assert comp.apply_body_preset("tor")
    assert_eq((export(face), export(style)), untouched, "Body preset isolation")
    assert_eq(comp.get_gender(), unreal.CharacterGender.MALE, "Body preset gender flip")
    assert_close(comp.get_scalar_parameter("shoulders"), 0.35, 1e-5, "Body preset morph")
    reset_scalar("waist")
    assert not comp.apply_body_preset("missing_preset")
    assert not comp.apply_face_preset("missing_preset")

    fields = {
        face: {"face_bases", "scalars", "override_right_eye_color"},
        body: {"scalars", "hidden_body_zones"},
        style: {"slots", "scalars", "override_facial_hair_color", "override_eyebrow_color",
                "skin_tint", "underwear_mode"},
    }
    for section in fields:
        assert comp.apply_preset("maura")
        comp.set_underwear_mode(unreal.CustomizationUnderwearMode.TOP_AND_BOTTOM)
        comp.set_skin_tint(unreal.LinearColor(0.8, 0.9, 0.7, 1.0))
        comp.set_facial_hair_color_override_enabled(True)
        comp.set_eyebrow_color_override_enabled(True)
        assert comp.set_right_eye_color(0.14, 0.5)
        assert comp.set_scalar_parameter("eye_left_cloudiness", 0.42)
        payload = export(section)
        assert_eq(set(json.loads(payload)), fields[section], "Section field names")
        source_full = comp.export_state_to_json()
        assert comp.apply_preset("tor")
        comp.set_underwear_mode(unreal.CustomizationUnderwearMode.BOTTOM_ONLY)
        untouched = {other: export(other) for other in fields if other != section}
        assert comp.import_section_from_json(payload, section)
        assert_eq(export(section), payload, "Section round-trip")
        assert_eq({other: export(other) for other in untouched}, untouched, "Section import isolation")
        expected_gender = unreal.CharacterGender.FEMALE if section == body else unreal.CharacterGender.MALE
        assert_eq(comp.get_gender(), expected_gender, "Section import gender")
        assert comp.import_section_from_json(source_full, section), "Section import from full payload"
        assert_eq({other: export(other) for other in untouched}, untouched, "Full payload section isolation")
        snapshot = comp.export_state_to_json()
        assert not comp.import_section_from_json("bad json", section)
        assert not comp.import_section_from_json('{"scalars":{"not_a_parameter":1}}', section)
        assert_eq(comp.export_state_to_json(), snapshot, "Rejected import is atomic")
    assert not comp.import_section_from_json('{"scalars":{"height":0.5,"weight":"bad"}}', body)
    assert_eq(comp.export_state_to_json(), snapshot, "Invalid scalar import is atomic")
    assert not comp.import_section_from_json('{"slots":{"hair":"removed_hair"}}', style)
    assert comp.import_section_from_json('{"scalars":{"height":10,"body_sex":-10}}', body)
    assert_close(comp.get_scalar_parameter("height"), 1.0, 1e-5, "Section import clamps height")
    assert_close(comp.get_scalar_parameter("body_sex"), -1.0, 1e-5, "Section import clamps body_sex")
    assert_eq(comp.get_gender(), unreal.CharacterGender.FEMALE, "Partial body import gender")
    full = comp.export_state_to_json()
    assert_eq(export(sections.FULL), full, "Full section export")
    assert comp.import_section_from_json(full, sections.FULL)
    assert_eq(comp.export_state_to_json(), full, "Full section round-trip")


def verify_skin_and_body_visibility(comp, body_mesh, face_mesh):
    lib = unreal.MaterialEditingLibrary
    skins = ("fair", "freckles", "weathered", "olive", "brown", "dark")
    tint_parameter = "Basecolor Global Multiply"
    hide_parameter = "HideMaskTexture"
    zone_field = "hidden_body_zones"
    white = unreal.LinearColor(1.0, 1.0, 1.0, 1.0)
    tint = unreal.LinearColor(1.25, 0.625, 0.875, 1.0)
    head_slots = [i for i, slot in enumerate(face_mesh.get_skeletal_mesh_asset().materials)
                  if str(slot.material_slot_name).lower().startswith("head_")]
    assert head_slots, "Missing head material slots for tint verification"
    body_section = unreal.CustomizationSection.BODY
    style_section = unreal.CustomizationSection.HAIR_AND_STYLE

    def material_objects():
        return {obj.get_path_name() for obj in unreal.ObjectIterator(unreal.MaterialInstanceDynamic)
                if obj.get_outer() in (body_mesh, face_mesh)}

    def channels(color):
        return color.r, color.g, color.b, color.a

    def assert_tint(multiplier):
        for mesh, slot in [(body_mesh, 0), *((face_mesh, i) for i in head_slots)]:
            mid = mesh.get_material(slot)
            parent = mid.get_editor_property("parent")
            assert lib.get_material_instance_static_switch_parameter_value(parent, "Use Global Adjustments")
            assert not lib.get_material_instance_static_switch_parameter_value(parent, "Use Baked Material")
            default = lib.get_material_instance_vector_parameter_value(parent, tint_parameter)
            actual = channels(mid.get_vector_parameter_value(tint_parameter))
            expected = tuple(a * b for a, b in zip(channels(default), channels(multiplier)))
            assert_eq(actual, expected, f"{parent.get_name()} [{slot}] skin tint")
            post_bake = tint_parameter + " Post-Bake"
            assert_eq(channels(mid.get_vector_parameter_value(post_bake)),
                      channels(lib.get_material_instance_vector_parameter_value(parent, post_bake)),
                      "Post-Bake parameter stays at its inherited value")

    content = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()))
    registry = json.loads((content / "CharacterLab/MetaHuman/CustomizationRegistry.json").read_text())
    zone_map = (content / registry["body_visibility_zone_map"]).read_bytes()
    assert_eq(len(zone_map), 256 * 256, "Baked zone texture dimensions")
    protected_count = zone_map.count(3)
    assert protected_count > 0, "Missing protected neck/collar texels"

    comp.clear_hidden_body_zones()
    warmed = {}
    for skin in skins:
        assert comp.set_asset_slot("skin", skin)
        body_mid = body_mesh.get_material(0)
        parent = body_mid.get_editor_property("parent")
        assert lib.get_material_instance_static_switch_parameter_value(parent, "Use Body Hider")
        assert_eq(parent.get_blend_mode(), unreal.BlendMode.BLEND_MASKED, "Body Hider blend mode")
        for scalar, expected in (("HideMaskMinKeepValue", 0.9), ("HideMaskMaxCullValue", 0.1),
                                 ("HideMaskMaxShrinkDistance", 0.0)):
            assert_close(lib.get_material_instance_scalar_parameter_value(parent, scalar), expected,
                         1e-6, f"{skin} {scalar}")
        inherited_mask = lib.get_material_instance_texture_parameter_value(parent, hide_parameter)
        assert_eq(body_mid.get_texture_parameter_value(hide_parameter), inherited_mask, "Inherited body mask")
        face_mids = [face_mesh.get_material(slot) for slot in head_slots]
        face_masks = [mid.get_texture_parameter_value(hide_parameter) for mid in face_mids]
        warmed[skin] = body_mid, inherited_mask, face_mids
        comp.set_skin_tint(white)
        assert_tint(white)
        comp.set_skin_tint(tint)
        assert_tint(tint)
        comp.set_hidden_body_zones_mask(0xFF)
        assert body_mid.get_texture_parameter_value(hide_parameter) != inherited_mask
        assert_tint(tint)
        assert_eq([mid.get_texture_parameter_value(hide_parameter) for mid in face_mids], face_masks,
                  "Body masking never overrides head slots")
        comp.clear_hidden_body_zones()
        assert_eq(body_mid.get_texture_parameter_value(hide_parameter), inherited_mask, "Restored body mask")

    zone = unreal.BodyVisibilityZone
    assert not comp.is_body_zone_hidden(zone.TORSO)
    comp.set_body_zone_hidden(zone.TORSO, True)
    comp.set_body_zone_hidden(zone.HANDS, True)
    assert comp.is_body_zone_hidden(zone.TORSO) and comp.is_body_zone_hidden(zone.HANDS)
    assert_eq(comp.get_hidden_body_zones_mask(), 9, "SetBodyZoneHidden combines bits")
    comp.set_body_zone_hidden(zone.TORSO, False)
    assert not comp.is_body_zone_hidden(zone.TORSO) and comp.is_body_zone_hidden(zone.HANDS)
    comp.set_hidden_body_zones_mask(0x1FF)
    assert_eq(comp.get_hidden_body_zones_mask(), 0xFF, "Unsupported zone bits stripped")

    mask_textures = {}
    for bits in [*(1 << bit for bit in range(8)), 9, 0xFF]:
        comp.set_hidden_body_zones_mask(bits)
        texture = body_mesh.get_material(0).get_texture_parameter_value(hide_parameter)
        assert_mask_texture(texture)
        mask_textures[bits] = texture

    initial_mids = material_objects()
    for skin in skins:
        assert comp.set_asset_slot("skin", skin)
        assert_tint(tint)
        body_mid, inherited_mask, face_mids = warmed[skin]
        for bits, texture in mask_textures.items():
            comp.set_hidden_body_zones_mask(bits)
            assert_eq(body_mid.get_texture_parameter_value(hide_parameter), texture, "Reuse combined mask")
            comp.set_skin_tint(white)
            assert_tint(white)
            comp.clear_hidden_body_zones()
            assert_eq(body_mesh.get_material(0), body_mid, "Reuse existing body MID")
            assert_eq(body_mid.get_texture_parameter_value(hide_parameter), inherited_mask, "Restore original mask")
            assert_eq([face_mesh.get_material(slot) for slot in head_slots], face_mids, "Reuse head MIDs")
            comp.set_skin_tint(tint)
    assert_eq(material_objects(), initial_mids, "Tint drags and mask toggles allocate zero MIDs after warm-up")

    comp.set_skin_tint(unreal.LinearColor(-1.0, 4.0, float("nan"), 0.2))
    clamped_tint = unreal.LinearColor(0.0, 2.0, 1.0, 1.0)
    assert_eq(channels(comp.get_skin_tint()), channels(clamped_tint), "SetSkinTint range, finiteness and alpha")
    assert_tint(clamped_tint)

    comp.set_skin_tint(tint)
    comp.set_hidden_body_zones_mask(9)
    snapshot = comp.export_state_to_json()
    body_json = comp.export_section_to_json(body_section)
    style_json = comp.export_section_to_json(style_section)
    comp.set_skin_tint(white)
    comp.clear_hidden_body_zones()
    assert comp.import_state_from_json(snapshot)
    assert_eq(comp.export_state_to_json(), snapshot, "Full skin tint and mask round-trip")
    assert_tint(tint)
    assert_eq(comp.get_hidden_body_zones_mask(), 9, "Restored full body visibility mask")
    assert_eq(body_mesh.get_material(0).get_texture_parameter_value(hide_parameter), mask_textures[9],
              "Full import updates body material immediately")
    comp.clear_hidden_body_zones()
    assert comp.import_section_from_json(body_json, body_section)
    assert_eq(comp.export_section_to_json(body_section), body_json, "Body mask section round-trip")
    comp.set_skin_tint(white)
    assert comp.import_section_from_json(style_json, style_section)
    assert_tint(tint)
    assert_eq(comp.get_hidden_body_zones_mask(), 9, "Style import preserves body visibility mask")
    assert comp.import_state_from_json('{"schema_version":1,"skin_tint":[-0.1,8,0.5]}')
    assert_eq(comp.get_hidden_body_zones_mask(), 0, "Legacy v1 missing mask defaults to zero")
    assert_tint(unreal.LinearColor(0.0, 2.0, 0.5, 1.0))
    comp.set_hidden_body_zones_mask(9)
    assert comp.import_section_from_json('{"scalars":{"height":0.5}}', body_section)
    assert_eq(comp.get_hidden_body_zones_mask(), 0, "Legacy Body section missing mask defaults to zero")
    assert comp.import_section_from_json('{"hidden_body_zones":-247}', body_section)
    assert_eq(comp.get_hidden_body_zones_mask(), 9, "JSON bitmask restricted to eight bits")
    assert not comp.import_section_from_json('{"hidden_body_zones":1.1}', body_section)
    assert_eq(comp.get_hidden_body_zones_mask(), 9, "Rejected mask import is atomic")
    assert comp.randomize_appearance(7, unreal.CharacterGender.MALE, unreal.MedievalNpcArchetype.ANY)
    assert_eq(comp.get_hidden_body_zones_mask(), 9, "Randomization preserves body visibility mask")
    for reset in (comp.reset_body, lambda: comp.apply_preset("tor"), comp.reset_to_defaults):
        comp.set_body_zone_hidden(zone.TORSO, True)
        reset()
        assert_eq(comp.get_hidden_body_zones_mask(), 0, "Reset clears body visibility mask")

    unreal.log(f"VERIFY_SKIN_AND_BODY_VISIBILITY skins={len(skins)} head_slots={len(head_slots)} "
               f"mask_combinations={len(mask_textures)} protected_texels={protected_count} "
               "new_mids=0")


def verify_outfit_slots(comp, char):
    body = comp.get_body_mesh()
    mesh = body.get_skeletal_mesh_asset()
    hair = next(c for c in char.get_components_by_class(unreal.GroomComponent)
                if c.get_name() == "CustomizationHairGroom")
    assert comp.set_gender(unreal.CharacterGender.FEMALE)
    mode = unreal.CustomizationUnderwearMode.AUTO_BY_SEX
    comp.set_underwear_mode(mode)
    # Warm both groom selections and each expected body mask texture.
    for hair_id in ("long_straight", "short_messy"):
        assert comp.set_asset_slot("hair", hair_id)
    hair_id = comp.get_asset_slot("hair")
    manual_mask, chest_mask, helmet_mask = 0x80, 0x03, 0x04
    textures = {}
    for mask in (manual_mask | chest_mask | helmet_mask, manual_mask | chest_mask, manual_mask):
        comp.set_hidden_body_zones_mask(mask)
        textures[mask] = body.get_material(0).get_texture_parameter_value("HideMaskTexture")
    assert len(set(textures.values())) == 3

    assert comp.set_scalar_parameter("shoulders", 0.4)
    assert comp.set_scalar_parameter("weight", -0.35)
    snapshot = comp.export_state_to_json()
    morphs = [(p.morph_positive, p.morph_negative) for p in comp.get_all_parameters()
              if str(p.id) in ("shoulders", "weight")]
    assert_eq(len(morphs), 2, "Outfit morph fixtures")

    def assert_morphs(*outfits):
        for names in morphs:
            expected = [body.get_morph_target(name) for name in names]
            assert max(expected) > 0.0, f"Inactive fixture morphs {names}"
            for outfit in outfits:
                for name, value in zip(names, expected):
                    assert_close(outfit.get_morph_target(name), value, 1e-4, str(name))

    def assert_layers(mask, top, hair_visible):
        assert_eq(comp.get_effective_hidden_body_zones_mask(), mask, "Effective body mask")
        assert_eq(comp.get_hidden_body_zones_mask(), manual_mask, "Saved body mask")
        assert_eq(body.get_material(0).get_texture_parameter_value("HideMaskTexture"),
                  textures[mask], "Applied body mask texture")
        assert_close(get_mid_scalar(body, 0, "Show Top Underwear"), top, 1e-4, "Top underwear")
        assert_eq(comp.get_underwear_mode(), mode, "Saved underwear mode")
        assert_eq(hair.is_visible(), hair_visible, "Groom visibility")

    def components():
        return set(char.get_components_by_class(unreal.SkeletalMeshComponent))

    def mids():
        return {obj.get_path_name() for obj in unreal.ObjectIterator(unreal.MaterialInstanceDynamic)}

    baseline = components()
    assert_layers(manual_mask, 1.0, True)
    warmed_mids = mids()
    assert comp.attach_outfit_slot("None", mesh) is None
    chest = comp.attach_outfit_slot("chest", mesh, chest_mask, True)
    helmet = comp.attach_outfit_slot("helmet", mesh, helmet_mask | 0x100, False, True)
    assert_eq(components() - baseline, {chest, helmet}, "Registered outfit components")
    for outfit in (chest, helmet):
        assert_eq(outfit.get_editor_property("leader_pose_component"), body, "Outfit pose leader")
        assert_eq(outfit.get_attach_parent(), body, "Outfit attachment")
    assert_morphs(chest, helmet)
    assert_layers(manual_mask | chest_mask | helmet_mask, 0.0, False)
    assert_eq(comp.get_asset_slot("hair"), hair_id, "Saved scalp hair")
    assert_eq(comp.export_state_to_json(), snapshot, "Runtime outfits preserve JSON")
    assert_eq(comp.attach_outfit_slot("chest", mesh, chest_mask, True), chest, "Reused chest component")
    assert_eq(comp.get_outfit_slot_mesh_component("chest"), chest, "Chest lookup")
    assert_eq(components() - baseline, {chest, helmet}, "No duplicate outfit components")

    follower = unreal.new_object(unreal.SkeletalMeshComponent)
    follower.set_skeletal_mesh_asset(mesh)
    comp.set_morph_follower_meshes([follower])
    assert comp.set_scalar_parameter("shoulders", -0.4)
    assert comp.set_scalar_parameter("weight", 0.35)
    assert_morphs(chest, helmet, follower)
    comp.set_morph_follower_meshes([])
    comp.apply_all()
    assert_eq(comp.get_asset_slot("hair"), hair_id, "ApplyAll preserves hair selection")
    assert not hair.is_visible()
    assert comp.set_asset_slot("hair", "long_straight")
    assert_eq(str(comp.get_asset_slot("hair")), "long_straight", "Hair selection under helmet")
    assert not hair.is_visible()
    assert comp.import_state_from_json(snapshot)
    assert_eq(comp.get_asset_slot("hair"), hair_id, "Imported hair selection under helmet")
    assert not hair.is_visible()

    assert comp.detach_outfit_slot("helmet")
    assert not comp.detach_outfit_slot("helmet")
    assert_layers(manual_mask | chest_mask, 0.0, True)
    assert_eq(components() - baseline, {chest}, "Detached helmet destroyed")
    assert comp.detach_outfit_slot("chest")
    assert_layers(manual_mask, 1.0, True)
    assert_eq(components(), baseline, "All detached components destroyed")

    assert comp.attach_outfit_slot("chest", mesh, chest_mask, True)
    assert comp.attach_outfit_slot("helmet", mesh, helmet_mask, False, True)
    assert comp.attach_outfit_slot("helmet", None) is None
    assert_layers(manual_mask | chest_mask, 0.0, True)
    assert comp.attach_outfit_slot("helmet", mesh, helmet_mask, False, True)
    comp.clear_outfit_slots()
    assert_layers(manual_mask, 1.0, True)
    for slot in ("chest", "helmet"):
        assert comp.get_outfit_slot_mesh_component(slot) is None
    assert_eq(components(), baseline, "Cleared outfit components destroyed")
    assert_eq(comp.export_state_to_json(), snapshot, "Outfit cleanup preserves JSON")
    assert_eq(mids() - warmed_mids, set(), "Outfit changes allocated new MIDs")
    unreal.log("VERIFY_OUTFIT_SLOTS slots=2 new_mids=0")


def verify_surface_materials(comp, body_mesh, face_mesh):
    lib = unreal.MaterialEditingLibrary
    face_asset = face_mesh.get_skeletal_mesh_asset()
    slots = {str(slot.material_slot_name): i for i, slot in enumerate(face_asset.materials)}
    head = [(face_mesh, i) for name, i in slots.items() if name.startswith("head_")]
    assert_eq(len(head), 6, "Face skin material slots")
    assert_eq(slots["teeth_shader_shader"], 1, "Teeth material slot")
    body = [(body_mesh, 0)]
    teeth = [(face_mesh, slots["teeth_shader_shader"])]
    assert_eq(face_asset.materials[1].material_interface.get_name(),
              "MI_SKM_ParametricFace_teeth_shader_shader", "Teeth mesh material")
    scalar_bindings = {
        "skin_roughness": ("Roughness Global Offset", head + body, 1.0, 0.15),
        "skin_micro_normal": ("Micro Skin Normal Strength", head + body, 1.0, 0.30),
        "skin_micro_cavity": ("Micro Skin Cavity Specular Multiply", head + body, 1.0, 0.25),
        "skin_wetness": ("Wet Roughness Value", head, -1.0, 0.15),
        "teeth_wear": ("Teeth Roughness", teeth, 1.0, 0.16),
    }
    ids = (*scalar_bindings, "skin_freckles", "teeth_yellowing")
    snapshot = comp.export_state_to_json()
    options = comp.get_asset_options("skin")
    assert_eq(len(options), 6, "Registered skin pairs")
    freckles_asset = unreal.load_asset(next(s.primary_asset_path for s in options if str(s.id) == "freckles"))
    fallback_mask = lib.get_material_instance_texture_parameter_value(freckles_asset, "FrecklesMask")

    def mids():
        return {obj.get_path_name() for obj in unreal.ObjectIterator(unreal.MaterialInstanceDynamic)
                if obj.get_outer() in (face_mesh, body_mesh)}

    def check_values():
        for key, (param, bindings, scale, _) in scalar_bindings.items():
            amount = comp.get_scalar_parameter(key)
            for mesh, slot in bindings:
                mid = mesh.get_material(slot)
                parent = mid.get_editor_property("parent")
                base = lib.get_material_instance_scalar_parameter_value(parent, param)
                actual = get_mid_scalar(mesh, slot, param)
                if amount:
                    assert_close(actual, base + scale * amount, 1e-6, f"{key} on slot {slot}")
                else:
                    assert_eq(actual, base, f"Exact {key} default on slot {slot}")

        amount = comp.get_scalar_parameter("skin_freckles")
        for mesh, slot in head + body:
            mid = mesh.get_material(slot)
            parent = mid.get_editor_property("parent")
            face_amount = amount if mesh == face_mesh else 0.0
            for param, endpoint in (("FrecklesStrength", 0.9), ("Freckles", 1.0)):
                base = lib.get_material_instance_scalar_parameter_value(parent, param)
                actual = get_mid_scalar(mesh, slot, param)
                if face_amount:
                    assert_close(actual, base + (endpoint - base) * face_amount, 1e-6, f"{param} on slot {slot}")
                else:
                    assert_eq(actual, base, f"Exact {param} default on slot {slot}")
            mask = lib.get_material_instance_texture_parameter_value(parent, "FrecklesMask")
            if face_amount and mask.get_name() == "T_Flat_Grey_linear_C":
                mask = fallback_mask
            assert_eq(mid.get_texture_parameter_value("FrecklesMask"), mask, f"Freckles mask on slot {slot}")
            if mesh == body_mesh:
                wet = lib.get_material_instance_scalar_parameter_value(parent, "Wet Roughness Value")
                assert_eq(get_mid_scalar(mesh, slot, "Wet Roughness Value"), wet, "Body wetness stays at parent default")

        mid = face_mesh.get_material(1)
        parent = mid.get_editor_property("parent")
        tint_name = "Teeth Basecolor Multiply"
        base = lib.get_material_instance_vector_parameter_value(parent, tint_name)
        actual = mid.get_vector_parameter_value(tint_name)
        amount = comp.get_scalar_parameter("teeth_yellowing")
        assert_eq((actual.r, actual.a), (base.r, base.a), "Teeth tint red and alpha")
        if amount:
            assert_close(actual.g, base.g * (1.0 - 0.06 * amount), 1e-6, "Teeth tint green")
            assert_close(actual.b, base.b * (1.0 - 0.22 * amount), 1e-6, "Teeth tint blue")
        else:
            assert_eq((actual.g, actual.b), (base.g, base.b), "Exact teeth tint default")

    def set_amounts(fraction):
        for key, (_, _, _, maximum) in scalar_bindings.items():
            assert comp.set_scalar_parameter(key, maximum * fraction)
        assert comp.set_scalar_parameter("skin_freckles", fraction)
        assert comp.set_scalar_parameter("teeth_yellowing", fraction)

    for skin in options:
        assert comp.set_asset_slot("skin", skin.id)
        baseline = mids()
        live_mids = [mesh.get_material(slot) for mesh, slot in head + body + teeth]
        for fraction in (0.0, 0.25, 0.6, 1.0, 0.25, 0.0):
            set_amounts(fraction)
            check_values()
        assert comp.set_scalar_parameter("skin_roughness", -1.0)
        assert_close(comp.get_scalar_parameter("skin_roughness"), -0.15, 1e-6, "Roughness lower clamp")
        check_values()
        assert comp.reset_region("skin")
        assert_eq([mesh.get_material(slot) for mesh, slot in head + body + teeth], live_mids, "Live surface MIDs")
        assert_eq(mids() - baseline, set(), f"Surface sliders allocated MIDs for skin {skin.id}")

    set_amounts(0.6)
    comp.reset_body()
    for key in ("skin_roughness", "skin_micro_normal", "skin_micro_cavity"):
        assert_eq(comp.get_scalar_parameter(key), 0.0, f"Body reset {key}")
    assert comp.get_scalar_parameter("skin_wetness") > 0.0
    check_values()
    set_amounts(0.6)
    comp.reset_face()
    for key in ids:
        assert_eq(comp.get_scalar_parameter(key), 0.0, f"Face reset {key}")
    check_values()

    set_amounts(0.6)
    exported = comp.export_state_to_json()
    assert comp.reset_region("teeth")
    assert_eq(comp.get_scalar_parameter("teeth_yellowing"), 0.0, "Teeth region resets tone")
    assert_eq(comp.get_scalar_parameter("teeth_wear"), 0.0, "Teeth region resets wear")
    check_values()
    assert comp.import_state_from_json(exported)
    check_values()
    assert_eq(comp.export_state_to_json(), exported, "Lossless surface JSON round-trip")

    legacy = json.loads(exported)
    assert_eq(legacy["schema_version"], 1, "Surface JSON schema stays v1")
    for key in ids:
        del legacy["scalars"][key]
    assert comp.import_state_from_json(json.dumps(legacy)), "Legacy JSON with no surface fields"
    for key in ids:
        assert_eq(comp.get_scalar_parameter(key), 0.0, f"Legacy surface default {key}")
    check_values()
    assert comp.import_state_from_json(snapshot)
    unreal.log("VERIFY_SURFACE_MATERIALS skins=6 controls=7 head_slots=6 body_slots=1 teeth_slots=1 new_mids=0")


def verify_wound_weathering(comp, body, face):
    zone = unreal.WoundZone
    style = unreal.WoundStampStyle
    slots = [(body, 0)] + [(face, i) for i, slot in enumerate(face.get_skeletal_mesh_asset().materials)
                           if str(slot.material_slot_name).startswith("head_")]
    mids = lambda: [mesh.get_material(slot) for mesh, slot in slots]
    parent_name = lambda mid: mid.get_editor_property("parent").get_name()

    def allocations():
        material = {obj.get_path_name() for obj in unreal.ObjectIterator(unreal.MaterialInstanceDynamic)
                    if obj.get_outer() in (body, face)}
        textures = {obj.get_path_name() for obj in unreal.ObjectIterator(unreal.Texture2D)
                    if obj.get_path_name().startswith("/Engine/Transient.")}
        return material, textures

    def masks():
        return [mids()[slot].get_texture_parameter_value(parameter)
                for parameter in ("Blood Mask", "Dirt Mask") for slot in (0, 1)]

    def preserved():
        return [
            (mid.get_vector_parameter_value("Basecolor Global Multiply"),
             mid.get_scalar_parameter_value("Roughness Global Offset"),
             mid.get_scalar_parameter_value("Show Top Underwear"),
             mid.get_texture_parameter_value("HideMaskTexture") if index == 0
             else mid.get_texture_parameter_value("ScalpBakedOverlay"))
            for index, mid in enumerate(mids())
        ]

    original = comp.export_state_to_json()
    comp.set_skin_tint(unreal.LinearColor(0.81, 0.91, 0.87, 1.0))
    assert comp.set_scalar_parameter("skin_roughness", 0.6)
    comp.set_body_zone_hidden(unreal.BodyVisibilityZone.TORSO, True)
    clean_json = comp.export_state_to_json()
    assert "wounds" not in json.loads(clean_json)
    assert not comp.has_active_blood_or_dirt()
    clean_mids = mids()
    assert all(not parent_name(mid).endswith("_Weathering") for mid in clean_mids)
    clean_params = preserved()
    initial = allocations()

    assert not comp.add_wound_at_bone("missing_d5_bone")
    assert_eq(comp.export_state_to_json(), clean_json, "Unknown bone leaves state untouched")
    assert comp.add_wound_at_bone("spine_03", 0.85, 8.0, style.SPLATTER, 0.0, 31)
    warm_mids = mids()
    assert all(parent_name(mid) == parent_name(base) + "_Weathering" for mid, base in zip(warm_mids, clean_mids))
    assert_mask_texture(warm_mids[0].get_texture_parameter_value("Blood Mask"))
    assert_eq(warm_mids[1].get_texture_parameter_value("Blood Mask").get_path_name(),
              "/Engine/EngineResources/Black.Black", "Body-only hit leaves face blood on black fallback")
    assert comp.add_wound_at_bone("head", 0.90, 8.0, style.SLASH, 42.0, 12)
    comp.add_blood_at_zone(zone.TORSO, 0.70, 7)
    comp.add_blood_at_zone(zone.LEFT_CHEEK, 0.67, 8)
    assert_eq(preserved(), clean_params, "Weathering preserves tint, roughness, underwear and texture overlays")
    comp.set_skin_blood_dryness(0.75)
    for mid in mids():
        assert_close(mid.get_scalar_parameter_value("Blood Dryness"), 0.75, 1e-5, "Blood Dryness")
    comp.add_dirt_at_zone(zone.HANDS, 0.68, 37)
    assert_mask_texture(mids()[0].get_texture_parameter_value("Dirt Mask"))

    comp.set_skin_blood(0.25)
    comp.set_skin_dirt(0.5)
    warm_masks = masks()
    assert_eq(len(set(warm_masks)), 4, "Four separate transient weathering masks")
    for mask in warm_masks:
        assert_mask_texture(mask)
    warm = allocations()
    assert_eq(len(warm[0] - initial[0]), len(slots), "One weathering MID per skin slot")
    assert_eq(len(warm[1] - initial[1]), 4, "Four weathering textures allocated at warmup")
    exported = comp.export_state_to_json()
    assert_eq(len(json.loads(exported)["wounds"]["stamps"]), 5, "All five stamps serialized")

    for seed in range(4):
        assert comp.add_wound_at_bone("spine_03", 0.85, 8.0, style.GRAZE, 0.0, seed)
        comp.wash_off(0.5)
        assert comp.has_active_blood_or_dirt()
        assert_close(comp.get_skin_dirt(), 0.0, 1e-5, "Wash reduces global dirt")
        assert_close(comp.get_skin_blood(), 0.0, 1e-5, "Wash reduces global blood")
        comp.clear_wounds()
        assert not comp.has_active_blood_or_dirt()
        assert_eq(mids(), clean_mids, "Wash/clear restores clean MIDs")
        assert comp.import_state_from_json(exported)
        assert_eq(comp.export_state_to_json(), exported, "Lossless D5 JSON round-trip")
        assert_eq(mids(), warm_mids, "Weathering MIDs reused after reactivation")
        assert_eq(masks(), warm_masks, "Mask textures reused after reactivation")

    comp.clear_blood()
    assert comp.has_active_blood_or_dirt()
    comp.clear_dirt()
    assert not comp.has_active_blood_or_dirt()
    assert_eq(allocations(), warm, "No new MID or texture objects after warmup")

    assert comp.import_state_from_json(exported)
    assert comp.import_state_from_json(clean_json), "Legacy v1 without wounds imports clean"
    assert_eq(comp.export_state_to_json(), clean_json, "Legacy v1 preserves its clean JSON")
    assert_eq(mids(), clean_mids, "Legacy v1 restores clean MIDs")
    for reset in (comp.reset_to_defaults, lambda: comp.apply_preset("tor"),
                  lambda: comp.randomize_appearance(7, unreal.CharacterGender.MALE)):
        assert comp.import_state_from_json(exported)
        reset()
        assert not comp.has_active_blood_or_dirt()
        assert "wounds" not in json.loads(comp.export_state_to_json())
    assert comp.import_state_from_json(original)
    unreal.log("VERIFY_D5_PASS materials=12 masks=4 new_mids_after_warmup=0 new_textures_after_warmup=0 "
               "json_round_trip=ok legacy_v1=clean")


def verify_randomization(comp, char):
    archetype = unreal.MedievalNpcArchetype
    male, female = unreal.CharacterGender.MALE, unreal.CharacterGender.FEMALE
    bounds = {str(p.id): (p.min_value, p.max_value) for p in comp.get_all_parameters()}
    owners = [comp.get_body_mesh(), comp.get_face_mesh(), *char.get_components_by_class(unreal.GroomComponent)]

    def material_objects():
        return {obj.get_path_name() for obj in unreal.ObjectIterator(unreal.MaterialInstanceDynamic)
                if obj.get_outer() in owners}

    def generate(seed, gender, kind):
        assert comp.randomize_appearance(seed, gender, kind), f"Randomize failed for {seed}, {gender}, {kind}"
        assert_eq(comp.get_underwear_mode(), unreal.CustomizationUnderwearMode.TOP_AND_BOTTOM, "Randomize underwear")
        exported = comp.export_state_to_json()
        state = json.loads(exported)
        scalars, slots, bases = state["scalars"], state["slots"], state["face_bases"]
        is_female = gender == female
        assert_eq(state["gender"], "female" if is_female else "male", "Randomized gender")
        assert set(scalars) == set(bounds), "Generated scalar keys differ from registry"
        for key, value in scalars.items():
            lo, hi = bounds[key]
            assert lo - 1e-6 <= value <= hi + 1e-6, (key, value, lo, hi)
        assert 0.55 - 1e-6 <= scalars["body_sex"] * (-1 if is_female else 1) <= 1.0
        assert 1 <= len(bases) <= 2
        assert_close(sum(bases.values()), 1.0, 1e-6, "Randomized base weights")
        assert bases.keys() <= ({"lark", "rowan"} if is_female else {"iron", "ash", "cedar", "reed"})
        assert scalars["cheekbones"] <= 0.45 + 1e-6
        assert not (scalars["eye_left_cloudiness"] and scalars["eye_right_cloudiness"])
        assert slots["eyebrows"].lower() != "none" and slots["eyelashes"].lower() != "none"
        if is_female:
            assert_eq(slots["beard"].lower(), "none", "Female beard")
            assert_eq(slots["mustache"].lower(), "none", "Female mustache")
        if kind == archetype.MONK and not is_female:
            assert slots["hair"].lower() in {"hair_loss", "balding_stubble", "none", "bob_layered"}, slots
        if kind == archetype.ELDER:
            assert 0.55 - 1e-6 <= scalars["hair_white"] <= 0.95 + 1e-6
        if kind in (archetype.ELDER, archetype.PEASANT, archetype.BANDIT):
            assert scalars["teeth_yellowing"] >= 0.25 - 1e-6
            assert scalars["teeth_wear"] >= 0.04 - 1e-6
        if kind == archetype.NOBLE:
            assert scalars["teeth_yellowing"] <= 0.18 + 1e-6
            assert scalars["teeth_wear"] <= 0.04 + 1e-6
        return exported, state

    comp.set_underwear_mode(unreal.CustomizationUnderwearMode.TOP_AND_BOTTOM)
    seeds = [(seed, male if seed % 2 == 0 else female, archetype.ANY) for seed in range(20)]
    fixtures = seeds + [(seed, male, archetype.MONK) for seed in range(8)] + [
        (seed, gender, archetype.ELDER) for seed in range(8) for gender in (male, female)
    ] + [(42, male, kind) for kind in (archetype.NOBLE, archetype.PEASANT, archetype.BANDIT)]
    exported = {}
    skins, hairs, bases, blends = set(), set(), set(), set()
    for fixture in fixtures:
        payload, state = generate(*fixture)
        exported[fixture] = payload
        if fixture[2] == archetype.ANY:
            skins.add(state["slots"]["skin"])
            hairs.add(state["slots"]["hair"])
            bases.update(state["face_bases"])
            blends.add(tuple(state["face_bases"]))
    assert_eq(len({exported[fixture] for fixture in seeds}), 20, "Sequential seed diversity")
    assert min(len(skins), len(hairs), len(bases), len(blends)) > 1, "Insufficient slot or face diversity"

    warmed_mids = material_objects()
    for fixture in reversed(fixtures):
        assert_eq(generate(*fixture)[0], exported[fixture], f"Seed determinism for {fixture}")
    final_mids = material_objects()
    assert_eq(final_mids - warmed_mids, set(), "Repeated randomization allocated new MIDs")
    unreal.log(f"VERIFY_RANDOMIZE seeds=20 unique_json=20 skins={len(skins)} hairs={len(hairs)} "
               f"bases={len(bases)} base_combinations={len(blends)} new_mids={len(final_mids - warmed_mids)}")


def run():
    # A3: verify DefaultGame.ini stages CharacterLab/MetaHuman as UFS (so CustomizationRegistry.json is staged without uncooked uassets)
    ini_path = os.path.join(unreal.Paths.project_config_dir(), "DefaultGame.ini")
    with open(ini_path, "r", encoding="utf-8") as fh:
        ini_text = fh.read()
    assert '+DirectoriesToAlwaysStageAsUFS=(Path="CharacterLab/MetaHuman")' in ini_text, (
        f"Missing UFS staging entry in {ini_path}"
    )

    actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    char = actor_sub.spawn_actor_from_class(
        unreal.Character, unreal.Vector(0.0, 0.0, 200.0), unreal.Rotator(0.0, 0.0, 0.0)
    )
    assert char is not None, "Failed to spawn test ACharacter"

    try:
        comp = unreal.new_object(unreal.CharacterCustomizationComponent, outer=char)
        assert comp is not None, "Failed to construct UCharacterCustomizationComponent"

        # B3 default safety check (UE Python strips leading 'b' from bool UPROPERTY names)
        assert_eq(comp.get_editor_property("scale_character_jump_velocity"), False,
                  "bScaleCharacterJumpVelocity must default to False")
        assert_eq(comp.get_editor_property("apply_height_to_actor_scale"), True,
                  "bApplyHeightToActorScale must default to True")

        move = char.character_movement
        move.jump_z_velocity = 777.0

        # A2 + setup: InitializeOnMesh uses standalone UMetaHumanFaceFollowAnimInstance
        ok_init = comp.initialize_on_mesh(char.mesh, False)
        assert ok_init, "InitializeOnMesh failed"

        face_mesh = comp.get_face_mesh()
        body_mesh = comp.get_body_mesh()
        assert face_mesh is not None and body_mesh is not None, "Body/Face mesh missing after InitializeOnMesh"
        assert_eq(face_mesh.anim_class.get_name(), "MetaHumanFaceFollowAnimInstance",
                  "FaceMesh should use standalone UMetaHumanFaceFollowAnimInstance")

        # G2 also works as the first material operation when defaults are deferred.
        comp.set_body_zone_hidden(unreal.BodyVisibilityZone.TORSO, True)
        cold_body_mid = body_mesh.get_material(0)
        assert isinstance(cold_body_mid, unreal.MaterialInstanceDynamic)
        assert_eq(cold_body_mid.get_texture_parameter_value("HideMaskTexture").blueprint_get_size_x(),
                  256, "A body zone applies before the first ApplyAll")
        comp.clear_hidden_body_zones()
        comp.apply_all()

        # A4: full asset, morph, baked texture, preset, and JSON round-trip validation
        # UE Python collapses `bool Func(FString& Out)` into `Optional[str]` (or `(bool, str)` depending on metadata)
        val_res = comp.validate_registry_and_bindings()
        if isinstance(val_res, tuple):
            ok_val, report = val_res
        else:
            ok_val = val_res is not None
            report = val_res or ""
        unreal.log(f"VERIFY_VALIDATE ok={ok_val} report={report}")
        assert ok_val, f"ValidateRegistryAndBindings failed: {report}"
        assert_eq(report, "OK (params=70, bases=6, skins=6, grooms=45, baked=17, presets=6)",
                  "ValidateRegistryAndBindings report")

        # B2: verify MID reuse across repeated slider drags (no churn!)
        body_mid_0 = body_mesh.get_material(0)
        face_asset = face_mesh.get_skeletal_mesh_asset()
        head_slot = next(
            i for i, m in enumerate(face_asset.materials)
            if "head" in str(m.material_slot_name).lower()
        )
        eye_slot = next(
            i for i, m in enumerate(face_asset.materials)
            if "eyeleft" in str(m.material_slot_name).lower()
        )
        face_mid_0 = face_mesh.get_material(head_slot)
        eye_mid_0 = face_mesh.get_material(eye_slot)
        assert isinstance(body_mid_0, unreal.MaterialInstanceDynamic), "Body slot 0 not MID"
        assert isinstance(face_mid_0, unreal.MaterialInstanceDynamic), "Face head slot not MID"
        assert isinstance(eye_mid_0, unreal.MaterialInstanceDynamic), "Eye slot not MID"

        hair_comp = next(
            c for c in char.get_components_by_class(unreal.GroomComponent)
            if "Hair" in c.get_name()
        )
        hair_mid_0 = hair_comp.get_material(0)
        assert isinstance(hair_mid_0, unreal.MaterialInstanceDynamic), "Hair groom slot 0 not MID"

        for step in range(5):
            comp.set_scalar_parameter("eye_hue", 0.15 + 0.1 * step)
            comp.set_scalar_parameter("hair_melanin", 0.2 + 0.15 * step)
            comp.set_scalar_parameter("hair_redness", 0.1 + 0.1 * step)

        assert_eq(body_mesh.get_material(0), body_mid_0, "Body MID must be reused across slider drags")
        assert_eq(face_mesh.get_material(head_slot), face_mid_0, "Face MID must be reused across slider drags")
        assert_eq(face_mesh.get_material(eye_slot), eye_mid_0, "Eye MID must be reused across slider drags")
        assert_eq(hair_comp.get_material(0), hair_mid_0, "Hair groom MID must be reused across slider drags")

        # B3: height scale safety (does NOT clobber JumpZVelocity by default, respects opt-in & actor-scale toggle)
        comp.set_scalar_parameter("height", 1.0)
        assert_close(comp.get_height_scale_multiplier(), 1.10, 1e-4, "Height multiplier at +1.0")
        assert_close(move.jump_z_velocity, 777.0, 1e-3,
                     "JumpZVelocity must NOT be overwritten when bScaleCharacterJumpVelocity=False")
        assert_close(char.get_actor_scale3d().z, 1.10, 1e-3, "ActorScale3D should track height when enabled")

        comp.set_editor_property("apply_height_to_actor_scale", False)
        comp.set_scalar_parameter("height", -1.0)
        assert_close(comp.get_height_scale_multiplier(), 0.90, 1e-4, "Height multiplier at -1.0")
        assert_close(char.get_actor_scale3d().z, 1.10, 1e-3,
                     "ActorScale3D must NOT change when bApplyHeightToActorScale=False")

        comp.set_editor_property("apply_height_to_actor_scale", True)
        comp.set_editor_property("scale_character_jump_velocity", True)
        comp.set_scalar_parameter("height", 0.0)
        assert_close(move.jump_z_velocity, 777.0, 1e-2,
                     "Opt-in JumpZVelocity scaling must use character's own base (777), not hardcoded 460")
        comp.set_scalar_parameter("height", 1.0)
        assert_close(move.jump_z_velocity, 777.0 * math.sqrt(1.10), 1e-1,
                     "Opt-in JumpZVelocity scaling at height=+1.0")

        # B4: explicit underwear controls synchronized on both BodyMesh and FaceMesh
        comp.set_show_underwear(True, True)
        assert_eq(comp.get_underwear_mode(), unreal.CustomizationUnderwearMode.TOP_AND_BOTTOM, "TopAndBottom mode")
        assert_close(get_mid_scalar(body_mesh, 0, "Show Top Underwear"), 1.0, 1e-4, "Body top underwear ON")
        assert_close(get_mid_scalar(face_mesh, head_slot, "Show Top Underwear"), 1.0, 1e-4, "Face top underwear ON")

        comp.set_show_underwear(False, True)
        assert_eq(comp.get_underwear_mode(), unreal.CustomizationUnderwearMode.BOTTOM_ONLY, "BottomOnly mode")
        assert_close(get_mid_scalar(body_mesh, 0, "Show Top Underwear"), 0.0, 1e-4, "Body top underwear OFF")
        assert_close(get_mid_scalar(face_mesh, head_slot, "Show Top Underwear"), 0.0, 1e-4, "Face top underwear OFF")

        comp.set_show_underwear(False, False)
        assert_eq(comp.get_underwear_mode(), unreal.CustomizationUnderwearMode.HIDDEN, "Hidden mode")
        assert_close(get_mid_scalar(body_mesh, 0, "Show Top Underwear"), 0.0, 1e-4, "Body top underwear OFF in Hidden")
        hidden_mask = body_mesh.get_material(0).get_texture_parameter_value("Underwear_Mask")
        assert hidden_mask is not None and hidden_mask.blueprint_get_size_x() == 2, (
            f"Expected 2x2 blank Underwear_Mask in Hidden mode, got {hidden_mask}"
        )

        # Switching back restores original T_Underwear_M
        comp.set_underwear_mode(unreal.CustomizationUnderwearMode.AUTO_BY_SEX)
        restored_mask = body_mesh.get_material(0).get_texture_parameter_value("Underwear_Mask")
        assert restored_mask is not None and restored_mask.blueprint_get_size_x() > 2, (
            f"Expected original T_Underwear_M restored, got {restored_mask}"
        )

        # Verify MID still reused even across underwear toggles!
        assert_eq(body_mesh.get_material(0), body_mid_0, "Body MID must be reused across underwear mode changes")
        assert_eq(face_mesh.get_material(head_slot), face_mid_0, "Face MID must be reused across underwear mode changes")

        eye_slots = verify_color_customization(comp, char, face_mesh, head_slot)

        # A5: resilient ImportStateFromJson (legacy v1 without underwear_mode, partial JSON, removed ID, future schema, invalid JSON)
        legacy_v1 = json.dumps({
            "schema_version": 1,
            "gender": "female",
            "slots": {"skin": "olive", "hair": "nonexistent_removed_hair_99",
                      "beard": "full_long", "mustache": "full"},
            "scalars": {"weight": 0.45, "height": 5.0, "hair_melanin": 0.21,
                        "hair_redness": 0.32, "hair_white": 0.29, "eye_hue": 0.19, "eye_value": 0.63},
        })
        assert comp.import_state_from_json(legacy_v1), "Legacy/partial v1 JSON with removed hair ID should import cleanly"
        assert_eq(comp.get_gender(), unreal.CharacterGender.FEMALE, "Imported female gender")
        assert_eq(comp.get_underwear_mode(), unreal.CustomizationUnderwearMode.AUTO_BY_SEX,
                  "Legacy v1 without underwear_mode should default to AutoBySex")
        assert_eq(str(comp.get_asset_slot("skin")), "olive", "Valid slot preserved")
        assert_eq(str(comp.get_asset_slot("hair")), "short_messy", "Removed hair ID should fall back to default")
        assert_eq(str(comp.get_asset_slot("eyebrows")), "natural", "Missing slot should backfill default")
        assert_close(comp.get_scalar_parameter("weight"), 0.45, 1e-4, "Valid scalar preserved")
        assert_close(comp.get_scalar_parameter("height"), 1.0, 1e-4, "Out-of-range scalar clamped")
        bases = comp.get_face_base_weights()
        assert "lark" in {str(k) for k in bases.keys()}, f"Missing female face_bases should backfill 'lark', got {bases}"

        migrated = comp.export_state_to_json()
        for field in OVERRIDE_FIELDS:
            assert_eq(json.loads(migrated)[field], False, f"Legacy v1 {field}")
        for groom in char.get_components_by_class(unreal.GroomComponent):
            if groom.get_name() in ("CustomizationBeardGroom", "CustomizationMustacheGroom"):
                assert_mid_scalars(groom, 0, GROOM_COLOR_PARAMS, (0.21, 0.32, 0.29))
            elif groom.get_name() == "CustomizationEyebrowsGroom":
                assert_mid_scalars(groom, 0, GROOM_COLOR_PARAMS, (0.46, 0.32, 0.29))
        assert_mid_scalars(face_mesh, head_slot, EYEBROW_OVERLAY_PARAMS, (0.46, 0.32, 0.29))
        for slot in eye_slots.values():
            assert_eye_color(face_mesh, slot, 0.19, 0.63)
            parent = face_asset.materials[slot].material_interface
            assert_eq(face_mesh.get_material(slot).get_editor_property("parent"), parent, "Legacy v1 clear eye")
        assert comp.import_state_from_json(migrated), "Import backfilled v1 export"
        assert_eq(comp.export_state_to_json(), migrated, "Legacy v1 export-import-export")

        future_v2 = json.dumps({
            "schema_version": 2,
            "gender": "male",
            "underwear_mode": "hidden",
            "slots": {"skin": "brown"},
        })
        assert comp.import_state_from_json(future_v2), "Future schema_version=2 should migrate best-effort"
        assert_eq(comp.get_underwear_mode(), unreal.CustomizationUnderwearMode.HIDDEN, "underwear_mode parsed from JSON")
        assert_eq(str(comp.get_asset_slot("skin")), "brown", "Future schema valid slot preserved")

        assert not comp.import_state_from_json('{"schema_version": 0, "gender": "male"}'), "schema_version=0 must fail"
        assert not comp.import_state_from_json('{"unrelated": true}'), "Unrecognized JSON object must fail"
        assert not comp.import_state_from_json("not valid json"), "Malformed JSON must fail"

        verify_partial_customization(comp)
        verify_skin_and_body_visibility(comp, body_mesh, face_mesh)
        verify_surface_materials(comp, body_mesh, face_mesh)
        verify_outfit_slots(comp, char)
        verify_wound_weathering(comp, body_mesh, face_mesh)
        verify_randomization(comp, char)
        unreal.log("VERIFY_CUSTOMIZATION_API_PASS: Registry, appearance, presets, serialization, materials and equipment verified.")
    finally:
        char.destroy_actor()


if __name__ == "__main__":
    try:
        run()
    except Exception as exc:
        unreal.log_error(f"VERIFY_CUSTOMIZATION_API_FAIL: {exc}")
        raise
