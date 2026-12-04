"""Generate ESP-IDF board selection and C bindings from board manifests."""

import argparse
from dataclasses import dataclass, replace
from functools import partial
import json
from pathlib import Path
import re
import sys


C_KEYWORDS = frozenset("""
    alignas alignof asm auto bool break case char const constexpr continue default do double
    else enum extern false float for goto if inline int long nullptr register restrict return
    short signed sizeof static static_assert struct switch thread_local true typedef typeof
    typeof_unqual union unsigned void volatile while
    _Alignas _Alignof _Atomic _BitInt _Bool _Complex _Decimal32 _Decimal64 _Decimal128
    _Generic _Imaginary _Noreturn _Static_assert _Thread_local
""".split())


class BoardError(ValueError):
    """Invalid board description or selection."""


def integer(value, location, minimum, maximum):
    if type(value) is not int or not minimum <= value <= maximum:
        raise BoardError(f"{location}: expected an integer in [{minimum}, {maximum}]")
    return str(value)


def boolean(value, location):
    if type(value) is not bool:
        raise BoardError(f"{location}: expected a boolean")
    return "true" if value else "false"


def enum_value(value, location, values):
    if not isinstance(value, str) or value not in values:
        raise BoardError(f"{location}: expected one of {', '.join(values)}")
    return values[value]


def integer_choice(value, location, values):
    if type(value) is not int or value not in values:
        raise BoardError(f"{location}: expected one of {', '.join(map(str, values))}")
    return str(value)


def array(value, location, length, item):
    if not isinstance(value, list) or len(value) != length:
        raise BoardError(f"{location}: expected an array of length {length}")
    items = [item(element, f"{location}[{index}]") for index, element in enumerate(value)]
    return "{ " + ", ".join(items) + " }"


@dataclass(frozen=True)
class Device:
    name: str
    driver: str
    config: dict[str, str]

    @property
    def kind(self):
        return self.driver.upper()


@dataclass(frozen=True)
class Board:
    name: str
    target: str
    version: tuple[int, int]
    devices: list[Device]

    @property
    def symbol(self):
        return "WT_BSP_BOARD_" + self.name.replace("-", "_")

    @property
    def drivers(self):
        return dict.fromkeys(device.driver for device in self.devices)


def require_fields(value, fields, location):
    if not isinstance(value, dict):
        raise BoardError(f"{location}: expected an object")
    missing = set(fields) - value.keys()
    extra = value.keys() - set(fields)
    if missing:
        raise BoardError(f"{location}: missing field(s) {', '.join(sorted(missing))}")
    if extra:
        raise BoardError(f"{location}: unknown field(s) {', '.join(sorted(extra))}")


def reject_duplicate_keys(pairs):
    value = {}
    for key, item in pairs:
        if key in value:
            raise BoardError(f"duplicate JSON field '{key}'")
        value[key] = item
    return value


def reject_constant(constant):
    raise BoardError(f"unexpected JSON constant {constant}")


def read_json(path):
    return json.loads(
        path.read_text(encoding="utf-8"),
        object_pairs_hook=reject_duplicate_keys,
        parse_constant=reject_constant,
    )


def field_converter(rule, location):
    if not isinstance(rule, dict):
        raise BoardError(f"{location}: expected a field rule object")
    kind = rule.get("type")
    if kind == "integer":
        if "values" in rule:
            require_fields(rule, ("type", "values"), location)
            values = rule["values"]
            if not isinstance(values, list) or not values or any(type(value) is not int for value in values):
                raise BoardError(f"{location}.values: expected a nonempty array of integers")
            return partial(integer_choice, values=values)

        require_fields(rule, ("type", "minimum", "maximum"), location)
        minimum, maximum = rule["minimum"], rule["maximum"]
        if type(minimum) is not int or type(maximum) is not int or minimum > maximum:
            raise BoardError(f"{location}: minimum and maximum must be ordered integers")
        return partial(integer, minimum=minimum, maximum=maximum)

    if kind == "boolean":
        require_fields(rule, ("type",), location)
        return boolean

    if kind == "enum":
        require_fields(rule, ("type", "values"), location)
        values = rule["values"]
        if not isinstance(values, dict) or not values:
            raise BoardError(f"{location}.values: expected a nonempty object mapping strings to C identifiers")
        for name, token in values.items():
            if (
                not isinstance(token, str)
                or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", token)
                or token in C_KEYWORDS
            ):
                raise BoardError(f"{location}.values.{name}: expected a non-keyword C identifier")
        return partial(enum_value, values=values)

    if kind == "array":
        require_fields(rule, ("type", "length", "items"), location)
        length = rule["length"]
        if type(length) is not int or length < 1:
            raise BoardError(f"{location}.length: expected a positive integer")
        return partial(array, length=length, item=field_converter(rule["items"], f"{location}.items"))

    raise BoardError(f"{location}.type: expected integer, boolean, enum or array")


def read_driver_fields(path):
    try:
        schema = read_json(path)
        if not isinstance(schema, dict):
            raise BoardError("expected an object mapping drivers to field rules")
        drivers = {}
        for driver, fields in schema.items():
            if not re.fullmatch(r"[a-z][a-z0-9_]*", driver) or driver in {"invalid", "count"}:
                raise BoardError(f"{driver}: expected a non-reserved lowercase driver identifier")
            if not isinstance(fields, dict):
                raise BoardError(f"{driver}: expected an object mapping fields to rules")
            converters = {}
            for field, rule in fields.items():
                location = f"{driver}.{field}"
                if not re.fullmatch(r"[a-z][a-z0-9_]*", field) or field in C_KEYWORDS:
                    raise BoardError(f"{location}: expected a non-keyword lowercase C field identifier")
                converters[field] = field_converter(rule, location)
            drivers[driver] = converters
        return drivers
    except (OSError, ValueError) as error:
        raise BoardError(f"{path}: {error}") from error


def read_board(path, driver_fields):
    name = path.parent.name
    try:
        if not re.fullmatch(r"[A-Z][A-Z0-9]*(?:[-_][A-Z0-9]+)*", name):
            raise BoardError("board directory must use uppercase letters, digits, '-' or '_'")
        data = read_json(path)
        require_fields(data, ("schema_version", "target", "version", "devices"), "board")
        integer(data["schema_version"], "schema_version", 1, 1)

        target = data["target"]
        if not isinstance(target, str) or not re.fullmatch(r"esp32[a-z0-9]*", target):
            raise BoardError("target: expected an ESP-IDF target name such as esp32p4")

        version = data["version"]
        if not isinstance(version, list) or len(version) != 2:
            raise BoardError("version: expected [major, minor]")
        integer(version[0], "version[0]", 0, 65535)
        integer(version[1], "version[1]", 0, 65535)

        if not isinstance(data["devices"], list):
            raise BoardError("devices: expected an array")
        names = set()
        devices = []
        for index, item in enumerate(data["devices"]):
            location = f"devices[{index}]"
            require_fields(item, ("name", "driver", "config"), location)
            device_name = item["name"]
            if (
                not isinstance(device_name, str)
                or not re.fullmatch(r"[A-Z][A-Z0-9_]*", device_name)
                or device_name in {"INVALID", "ID_COUNT"}
            ):
                raise BoardError(f"{location}.name: expected a non-reserved uppercase C identifier")
            if device_name in names:
                raise BoardError(f"{location}.name: duplicate device '{device_name}'")
            names.add(device_name)

            driver = item["driver"]
            if not isinstance(driver, str) or driver not in driver_fields:
                raise BoardError(f"{location}.driver: unknown driver {driver!r}")
            fields = driver_fields[driver]
            require_fields(item["config"], fields, f"{location}.config")
            config = {
                field: validate(item["config"][field], f"{location}.config.{field}")
                for field, validate in fields.items()
            }
            devices.append(Device(device_name, driver, config))
        return Board(name, target, (version[0], version[1]), devices)
    except (OSError, ValueError) as error:
        raise BoardError(f"{path}: {error}") from error


def read_boards(root, driver_fields):
    boards = {}
    symbols = {}
    for path in sorted(root.glob("*/board.json")):
        board = read_board(path, driver_fields)
        if board.symbol == "WT_BSP_BOARD_NAME" or board.symbol.startswith("WT_BSP_BOARD_HAS_"):
            raise BoardError(f"{path}: board name generates reserved Kconfig symbol {board.symbol}")
        if board.symbol in symbols:
            raise BoardError(
                f"{path}: {board.symbol} is also used by board '{symbols[board.symbol]}'"
            )
        symbols[board.symbol] = board.name
        boards[board.name] = board
    if not boards:
        raise BoardError(f"{root}: expected at least one <BOARD>/board.json")
    return boards


def write_generated(path, contents):
    if not path.exists() or path.read_text(encoding="utf-8") != contents:
        path.write_text(contents, encoding="utf-8")


def render_kconfig(boards):
    lines = [
        "# Generated from board.json manifests.",
        'menu "WT BSP"',
        "",
        "    choice WT_BSP_BOARD",
        '        prompt "Wireless-Tag board"',
        "",
    ]
    for board in boards:
        lines.extend([
            f"        config {board.symbol}",
            f'            bool "{board.name}"',
            f"            depends on IDF_TARGET_{board.target.upper()}",
        ])
        lines.extend(f"            select WT_BSP_BOARD_HAS_{driver.upper()}" for driver in board.drivers)
        lines.append("")
    lines.extend(["    endchoice", "", "    config WT_BSP_BOARD_NAME", "        string"])
    lines.extend(f'        default "{board.name}" if {board.symbol}' for board in boards)
    lines.extend(["", "endmenu", ""])
    return "\n".join(lines)


def configure_board(board, path):
    try:
        config = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise BoardError(f"{path}: {error}") from error
    if not isinstance(config, dict):
        raise BoardError(f"{path}: expected an ESP-IDF SDK configuration object")
    if config.get("WT_BSP_BOARD_NAME") != board.name or config.get("IDF_TARGET") != board.target:
        raise BoardError(f"{path}: expected board '{board.name}' for target '{board.target}'")

    devices = []
    for device in board.devices:
        key = f"WT_BSP_ENABLE_{device.kind}"
        enabled = config.get(key, False)
        if type(enabled) is not bool:
            raise BoardError(f"{path}: {key} must be a boolean")
        if enabled:
            devices.append(device)
    return replace(board, devices=devices)


def render_devices_header(board):
    lines = [
        "/* Generated from board.json and the selected ESP-IDF configuration. */",
        "#ifndef WT_BSP_BOARD_DEVICES_H",
        "#define WT_BSP_BOARD_DEVICES_H",
        "",
        "/** @brief Enabled devices on the selected board. Use symbolic names. */",
        "typedef enum {",
        "    WT_BSP_DEVICE_INVALID = -1,",
    ]
    lines.extend(f"    WT_BSP_DEVICE_{device.name}," for device in board.devices)
    lines.extend([
        "    WT_BSP_DEVICE_ID_COUNT,",
        "} wt_bsp_device_id_t;",
        "",
        "/** @brief Unique driver kinds used by the enabled devices. */",
        "typedef enum {",
        "    WT_BSP_DRIVER_INVALID = -1,",
    ])
    lines.extend(f"    WT_BSP_DRIVER_{driver.upper()}," for driver in board.drivers)
    lines.extend(["    WT_BSP_DRIVER_COUNT,", "} wt_bsp_driver_kind_t;", "", "#endif", ""])
    return "\n".join(lines)


def render_source(board):
    lines = [
        "/* Generated from board.json and the selected ESP-IDF configuration. */",
        '#include "wt_bsp_board_desc.h"',
        '#include "wt_bsp_board_port.h"',
    ]
    lines.extend(f'#include "wt_bsp_{driver}_port.h"' for driver in board.drivers)
    lines.extend(["", "static wt_bsp_board_obj_t s_board_info;", ""])
    for device in board.devices:
        lines.extend([
            f"static wt_bsp_{device.driver}_obj_t s_device_{device.name};",
            f"static const wt_bsp_{device.driver}_config_t s_config_{device.name} = {{",
        ])
        lines.extend(f"    .{field} = {value}," for field, value in device.config.items())
        lines.extend(["};", ""])
        for operation in ("init", "deinit"):
            arguments = f"&s_device_{device.name}"
            if operation == "init":
                arguments += f", &s_config_{device.name}"
            lines.extend([
                f"static esp_err_t {operation}_{device.name}(wt_bsp_device_id_t id, wt_bsp_driver_kind_t driver)",
                "{",
                f"    if (id != WT_BSP_DEVICE_{device.name} || driver != WT_BSP_DRIVER_{device.kind}) {{",
                "        return ESP_ERR_INVALID_ARG;",
                "    }",
                f"    return wt_bsp_{device.driver}_{operation}({arguments});",
                "}",
                "",
            ])

    if board.devices:
        lines.append("static const wt_bsp_device_desc_t s_devices[WT_BSP_DEVICE_ID_COUNT] = {")
        for device in board.devices:
            lines.extend([
                f"    [WT_BSP_DEVICE_{device.name}] = {{",
                f"        .driver = WT_BSP_DRIVER_{device.kind},",
                f"        .object = &s_device_{device.name},",
                f"        .init = init_{device.name},",
                f"        .deinit = deinit_{device.name},",
                "    },",
            ])
        lines.extend(["};", ""])

    lines.extend([
        "const wt_bsp_board_desc_t wt_bsp_selected_board = {",
        "    .info = {",
        f'        .name = "{board.name}",',
        f"        .version_major = {board.version[0]},",
        f"        .version_minor = {board.version[1]},",
        "    },",
        "    .board_info = &s_board_info,",
        "    .devices = s_devices," if board.devices else "    .devices = NULL,",
        "    .device_count = WT_BSP_DEVICE_ID_COUNT,",
        "};",
        "",
    ])
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--boards-dir", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    default_schema = Path(__file__).resolve().parents[1] / "driver_schema.json"
    parser.add_argument("--driver-schema", type=Path, default=default_schema)
    parser.add_argument("--board", help="Generate C bindings for a selected board")
    parser.add_argument("--sdkconfig-json", type=Path, help="Effective ESP-IDF SDK configuration for the selected board")
    args = parser.parse_args()
    if bool(args.board) != bool(args.sdkconfig_json):
        parser.error("--board and --sdkconfig-json must be supplied together")
    try:
        driver_fields = read_driver_fields(args.driver_schema)
        boards = read_boards(args.boards_dir, driver_fields)
        args.output_dir.mkdir(parents=True, exist_ok=True)
        if args.board is None:
            write_generated(args.output_dir / "Kconfig.projbuild", render_kconfig(boards.values()))
        else:
            board = boards.get(args.board)
            if board is None:
                raise BoardError(f"unknown selected board '{args.board}'")
            board = configure_board(board, args.sdkconfig_json)
            write_generated(args.output_dir / "board.c", render_source(board))
            write_generated(args.output_dir / "wt_bsp_board_devices.h", render_devices_header(board))
    except (BoardError, OSError) as error:
        print(f"WT BSP: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
