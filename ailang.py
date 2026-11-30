#!/usr/bin/env python3
"""AILang v0.1: Static Validator and Interpreter for an AI-Native Language."""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any

VALID_TYPES = {"Int", "Float", "Str", "Bool"}
VALID_EFFECTS = {"io"}
NUMERIC_TYPES = {"Int", "Float"}
MAX_RECURSION_DEPTH = 200


class AILangError(Exception):
    """Base error for AILang."""


class AILangValidationError(AILangError):
    """Raised when static type, effect, or schema validation fails."""


class AILangContractError(AILangError):
    """Raised when a pre-condition or post-condition fails at runtime."""


class AILangRuntimeError(AILangError):
    """Raised on runtime safety violations (e.g. division by zero)."""


def _check_literal_type(val: Any, expected_type: str, ctx: str) -> None:
    if expected_type == "Int":
        if isinstance(val, bool) or not isinstance(val, int):
            raise AILangValidationError(f"{ctx}: expected Int literal, got {type(val).__name__}")
    elif expected_type == "Float":
        if isinstance(val, bool) or not isinstance(val, (int, float)):
            raise AILangValidationError(f"{ctx}: expected Float literal, got {type(val).__name__}")
    elif expected_type == "Str":
        if not isinstance(val, str):
            raise AILangValidationError(f"{ctx}: expected Str literal, got {type(val).__name__}")
    elif expected_type == "Bool":
        if not isinstance(val, bool):
            raise AILangValidationError(f"{ctx}: expected Bool literal, got {type(val).__name__}")
    else:
        raise AILangValidationError(f"{ctx}: unknown type '{expected_type}'")


class TypeChecker:
    """Static type and effect checker for AILang AST."""

    def __init__(self, program: dict[str, Any]) -> None:
        self.program = program
        self.fn_sigs: dict[str, dict[str, Any]] = {}

    def validate(self) -> None:
        if not isinstance(self.program, dict):
            raise AILangValidationError("Program root must be a JSON object")
        if self.program.get("ailang_version") != "0.1":
            raise AILangValidationError("ailang_version must be '0.1'")

        functions = self.program.get("functions")
        if not isinstance(functions, dict) or not functions:
            raise AILangValidationError("'functions' must be a non-empty object")

        # Pass 1: register signatures
        for fn_name, fn_def in functions.items():
            self._register_signature(fn_name, fn_def)

        # Pass 2: validate contracts and bodies
        for fn_name, fn_def in functions.items():
            self._validate_function(fn_name, fn_def)

        # Pass 3: validate embedded tests
        tests = self.program.get("tests", [])
        if not isinstance(tests, list):
            raise AILangValidationError("'tests' must be a list")
        for idx, test_case in enumerate(tests):
            self._validate_test(idx, test_case)

        # Pass 4: validate entry point if present
        entry = self.program.get("entry")
        if entry is not None:
            if entry not in self.fn_sigs:
                raise AILangValidationError(f"Entry function '{entry}' is not defined")
            if self.fn_sigs[entry]["params"]:
                raise AILangValidationError(f"Entry function '{entry}' must take 0 parameters")

    def _register_signature(self, fn_name: str, fn_def: Any) -> None:
        if not isinstance(fn_def, dict):
            raise AILangValidationError(f"Function '{fn_name}' must be an object")
        params = fn_def.get("params", [])
        if not isinstance(params, list):
            raise AILangValidationError(f"Function '{fn_name}' params must be a list")

        param_types: list[tuple[str, str]] = []
        seen_names: set[str] = set()
        for p in params:
            if not isinstance(p, dict) or "name" not in p or "type" not in p:
                raise AILangValidationError(f"Invalid param in '{fn_name}': {p}")
            pname, ptype = p["name"], p["type"]
            if ptype not in VALID_TYPES:
                raise AILangValidationError(f"Unknown param type '{ptype}' in '{fn_name}'")
            if pname in seen_names:
                raise AILangValidationError(f"Duplicate param '{pname}' in '{fn_name}'")
            seen_names.add(pname)
            param_types.append((pname, ptype))

        ret_type = fn_def.get("returns")
        if ret_type not in VALID_TYPES:
            raise AILangValidationError(f"Invalid return type '{ret_type}' in '{fn_name}'")

        effects = fn_def.get("effects", [])
        if not isinstance(effects, list) or any(e not in VALID_EFFECTS for e in effects):
            raise AILangValidationError(f"Invalid effects in '{fn_name}': {effects}")

        self.fn_sigs[fn_name] = {
            "params": param_types,
            "returns": ret_type,
            "effects": set(effects),
        }

    def _validate_function(self, fn_name: str, fn_def: dict[str, Any]) -> None:
        sig = self.fn_sigs[fn_name]
        env = dict(sig["params"])

        for i, pre_expr in enumerate(fn_def.get("pre", [])):
            t = self._check_expr(pre_expr, env, set(), f"{fn_name}.pre[{i}]")
            if t != "Bool":
                raise AILangValidationError(f"{fn_name}.pre[{i}] must return Bool, got {t}")

        if "body" not in fn_def:
            raise AILangValidationError(f"Function '{fn_name}' missing 'body'")
        body_type = self._check_expr(fn_def["body"], env, sig["effects"], f"{fn_name}.body")
        if body_type != sig["returns"]:
            raise AILangValidationError(
                f"{fn_name}.body returns {body_type}, expected {sig['returns']}"
            )

        post_env = dict(env)
        post_env["result"] = sig["returns"]
        for i, post_expr in enumerate(fn_def.get("post", [])):
            t = self._check_expr(post_expr, post_env, set(), f"{fn_name}.post[{i}]")
            if t != "Bool":
                raise AILangValidationError(f"{fn_name}.post[{i}] must return Bool, got {t}")

    def _validate_test(self, idx: int, test_case: Any) -> None:
        ctx = f"tests[{idx}]"
        if not isinstance(test_case, dict):
            raise AILangValidationError(f"{ctx} must be an object")
        fn_name = test_case.get("call")
        if fn_name not in self.fn_sigs:
            raise AILangValidationError(f"{ctx}: unknown function '{fn_name}'")
        sig = self.fn_sigs[fn_name]
        args = test_case.get("args", [])
        if len(args) != len(sig["params"]):
            raise AILangValidationError(f"{ctx}: argument count mismatch for '{fn_name}'")
        for arg_expr, (_, expected_t) in zip(args, sig["params"]):
            actual_t = self._check_expr(arg_expr, {}, set(), f"{ctx}.args")
            if actual_t != expected_t:
                raise AILangValidationError(
                    f"{ctx}: arg type mismatch for '{fn_name}', got {actual_t}, expected {expected_t}"
                )
        if "expect" not in test_case:
            raise AILangValidationError(f"{ctx}: missing 'expect'")
        exp_t = self._check_expr(test_case["expect"], {}, set(), f"{ctx}.expect")
        if exp_t != sig["returns"]:
            raise AILangValidationError(
                f"{ctx}: expect type {exp_t} does not match return type {sig['returns']}"
            )

    def _check_expr(
        self, expr: Any, env: dict[str, str], allowed_effects: set[str], ctx: str
    ) -> str:
        if not isinstance(expr, dict) or "op" not in expr:
            raise AILangValidationError(f"{ctx}: expression must be an object with 'op'")
        op = expr["op"]

        if op == "lit":
            t = expr.get("type")
            if t not in VALID_TYPES or "value" not in expr:
                raise AILangValidationError(f"{ctx}: invalid literal node")
            _check_literal_type(expr["value"], t, ctx)
            return t

        if op == "var":
            name = expr.get("name")
            if name not in env:
                raise AILangValidationError(f"{ctx}: undefined variable '{name}'")
            return env[name]

        if op == "let":
            name = expr.get("name")
            if not isinstance(name, str) or not name:
                raise AILangValidationError(f"{ctx}: invalid let variable name")
            val_t = self._check_expr(expr.get("value"), env, allowed_effects, f"{ctx}.value")
            new_env = dict(env)
            new_env[name] = val_t
            return self._check_expr(expr.get("in"), new_env, allowed_effects, f"{ctx}.in")

        if op in {"add", "sub", "mul", "div", "pow"}:
            lt = self._check_expr(expr.get("left"), env, allowed_effects, f"{ctx}.left")
            rt = self._check_expr(expr.get("right"), env, allowed_effects, f"{ctx}.right")
            if lt not in NUMERIC_TYPES or lt != rt:
                raise AILangValidationError(
                    f"{ctx}: '{op}' requires matching numeric types (Int or Float), got {lt} and {rt}"
                )
            return lt

        if op == "mod":
            lt = self._check_expr(expr.get("left"), env, allowed_effects, f"{ctx}.left")
            rt = self._check_expr(expr.get("right"), env, allowed_effects, f"{ctx}.right")
            if lt != "Int" or rt != "Int":
                raise AILangValidationError(f"{ctx}: 'mod' requires Int, got {lt} and {rt}")
            return "Int"

        if op == "abs":
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at not in NUMERIC_TYPES:
                raise AILangValidationError(f"{ctx}: 'abs' requires numeric type, got {at}")
            return at

        if op == "to_float":
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Int":
                raise AILangValidationError(f"{ctx}: 'to_float' requires Int, got {at}")
            return "Float"

        if op == "to_int":
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Float":
                raise AILangValidationError(f"{ctx}: 'to_int' requires Float, got {at}")
            return "Int"

        if op == "str_concat":
            args = expr.get("args")
            if not isinstance(args, list) or not args:
                raise AILangValidationError(f"{ctx}: 'str_concat' requires non-empty 'args' list")
            for i, a in enumerate(args):
                at = self._check_expr(a, env, allowed_effects, f"{ctx}.args[{i}]")
                if at != "Str":
                    raise AILangValidationError(f"{ctx}: 'str_concat' arg {i} must be Str, got {at}")
            return "Str"

        if op == "str_len":
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Str":
                raise AILangValidationError(f"{ctx}: 'str_len' requires Str, got {at}")
            return "Int"

        if op in {"str_upper", "str_lower"}:
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Str":
                raise AILangValidationError(f"{ctx}: '{op}' requires Str, got {at}")
            return "Str"

        if op == "str_slice":
            st = self._check_expr(expr.get("str"), env, allowed_effects, f"{ctx}.str")
            s0 = self._check_expr(expr.get("start"), env, allowed_effects, f"{ctx}.start")
            s1 = self._check_expr(expr.get("end"), env, allowed_effects, f"{ctx}.end")
            if st != "Str" or s0 != "Int" or s1 != "Int":
                raise AILangValidationError(f"{ctx}: 'str_slice' requires (Str, Int, Int)")
            return "Str"

        if op == "str_contains":
            st = self._check_expr(expr.get("str"), env, allowed_effects, f"{ctx}.str")
            sub = self._check_expr(expr.get("sub"), env, allowed_effects, f"{ctx}.sub")
            if st != "Str" or sub != "Str":
                raise AILangValidationError(f"{ctx}: 'str_contains' requires (Str, Str)")
            return "Bool"

        if op == "str_replace":
            st = self._check_expr(expr.get("str"), env, allowed_effects, f"{ctx}.str")
            old = self._check_expr(expr.get("old"), env, allowed_effects, f"{ctx}.old")
            new = self._check_expr(expr.get("new"), env, allowed_effects, f"{ctx}.new")
            if st != "Str" or old != "Str" or new != "Str":
                raise AILangValidationError(f"{ctx}: 'str_replace' requires (Str, Str, Str)")
            return "Str"

        if op == "int_to_str":
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Int":
                raise AILangValidationError(f"{ctx}: 'int_to_str' requires Int, got {at}")
            return "Str"

        if op == "float_to_str":
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Float":
                raise AILangValidationError(f"{ctx}: 'float_to_str' requires Float, got {at}")
            return "Str"

        if op in {"eq", "neq"}:
            lt = self._check_expr(expr.get("left"), env, allowed_effects, f"{ctx}.left")
            rt = self._check_expr(expr.get("right"), env, allowed_effects, f"{ctx}.right")
            if lt != rt:
                raise AILangValidationError(f"{ctx}: '{op}' requires same types, got {lt} and {rt}")
            return "Bool"

        if op in {"lt", "lte", "gt", "gte"}:
            lt = self._check_expr(expr.get("left"), env, allowed_effects, f"{ctx}.left")
            rt = self._check_expr(expr.get("right"), env, allowed_effects, f"{ctx}.right")
            if lt not in NUMERIC_TYPES or lt != rt:
                raise AILangValidationError(
                    f"{ctx}: '{op}' requires matching numeric types, got {lt} and {rt}"
                )
            return "Bool"

        if op in {"and", "or"}:
            lt = self._check_expr(expr.get("left"), env, allowed_effects, f"{ctx}.left")
            rt = self._check_expr(expr.get("right"), env, allowed_effects, f"{ctx}.right")
            if lt != "Bool" or rt != "Bool":
                raise AILangValidationError(f"{ctx}: '{op}' requires Bool, got {lt} and {rt}")
            return "Bool"

        if op == "not":
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Bool":
                raise AILangValidationError(f"{ctx}: 'not' requires Bool, got {at}")
            return "Bool"

        if op == "if":
            ct = self._check_expr(expr.get("cond"), env, allowed_effects, f"{ctx}.cond")
            if ct != "Bool":
                raise AILangValidationError(f"{ctx}: 'if' condition must be Bool, got {ct}")
            tt = self._check_expr(expr.get("then"), env, allowed_effects, f"{ctx}.then")
            et = self._check_expr(expr.get("else"), env, allowed_effects, f"{ctx}.else")
            if tt != et:
                raise AILangValidationError(f"{ctx}: 'if' branches must match, got {tt} and {et}")
            return tt

        if op == "seq":
            steps = expr.get("steps")
            if not isinstance(steps, list) or not steps:
                raise AILangValidationError(f"{ctx}: 'seq' requires non-empty 'steps'")
            last_t = "Bool"
            for i, s in enumerate(steps):
                last_t = self._check_expr(s, env, allowed_effects, f"{ctx}.steps[{i}]")
            return last_t

        if op == "call":
            fn_name = expr.get("fn")
            if fn_name not in self.fn_sigs:
                raise AILangValidationError(f"{ctx}: unknown function '{fn_name}'")
            sig = self.fn_sigs[fn_name]
            missing_eff = sig["effects"] - allowed_effects
            if missing_eff:
                raise AILangValidationError(
                    f"{ctx}: calling '{fn_name}' requires effects {sorted(missing_eff)}"
                )
            args = expr.get("args", [])
            if len(args) != len(sig["params"]):
                raise AILangValidationError(f"{ctx}: argument count mismatch for '{fn_name}'")
            for i, (arg_expr, (_, exp_t)) in enumerate(zip(args, sig["params"])):
                act_t = self._check_expr(arg_expr, env, allowed_effects, f"{ctx}.args[{i}]")
                if act_t != exp_t:
                    raise AILangValidationError(
                        f"{ctx}.args[{i}]: expected {exp_t}, got {act_t}"
                    )
            return sig["returns"]

        if op == "print":
            if "io" not in allowed_effects:
                raise AILangValidationError(f"{ctx}: 'print' requires 'io' effect")
            at = self._check_expr(expr.get("arg"), env, allowed_effects, f"{ctx}.arg")
            if at != "Str":
                raise AILangValidationError(f"{ctx}: 'print' requires Str, got {at}")
            return "Bool"

        raise AILangValidationError(f"{ctx}: unsupported op '{op}'")


class Interpreter:
    """Deterministic interpreter with runtime contract enforcement."""

    def __init__(self, program: dict[str, Any], capture_output: bool = False) -> None:
        self.program = program
        self.functions = program["functions"]
        self.capture_output = capture_output
        self.outputs: list[str] = []

    def call_function(self, fn_name: str, args: list[Any], depth: int = 0) -> Any:
        if depth > MAX_RECURSION_DEPTH:
            raise AILangRuntimeError(f"Recursion limit exceeded in '{fn_name}'")
        fn_def = self.functions[fn_name]
        env = {p["name"]: val for p, val in zip(fn_def.get("params", []), args)}

        for i, pre_expr in enumerate(fn_def.get("pre", [])):
            if not self._eval(pre_expr, env, depth):
                raise AILangContractError(
                    f"Precondition {fn_name}.pre[{i}] failed for args={args}"
                )

        result = self._eval(fn_def["body"], env, depth)

        post_env = dict(env)
        post_env["result"] = result
        for i, post_expr in enumerate(fn_def.get("post", [])):
            if not self._eval(post_expr, post_env, depth):
                raise AILangContractError(
                    f"Postcondition {fn_name}.post[{i}] failed (result={result})"
                )

        return result

    def run_tests(self) -> list[dict[str, Any]]:
        results = []
        for idx, tc in enumerate(self.program.get("tests", [])):
            name = tc.get("name", f"test_{idx}")
            args = [self._eval(a, {}, 0) for a in tc.get("args", [])]
            expected = self._eval(tc["expect"], {}, 0)
            actual = self.call_function(tc["call"], args, 0)
            passed = actual == expected and type(actual) is type(expected)
            if isinstance(actual, float) and isinstance(expected, float):
                passed = math.isclose(actual, expected, rel_tol=1e-9, abs_tol=1e-12)
            results.append(
                {
                    "name": name,
                    "passed": passed,
                    "actual": actual,
                    "expected": expected,
                }
            )
        return results

    def _eval(self, expr: dict[str, Any], env: dict[str, Any], depth: int) -> Any:
        op = expr["op"]

        if op == "lit":
            val = expr["value"]
            return float(val) if expr["type"] == "Float" else val

        if op == "var":
            return env[expr["name"]]

        if op == "let":
            val = self._eval(expr["value"], env, depth)
            new_env = dict(env)
            new_env[expr["name"]] = val
            return self._eval(expr["in"], new_env, depth)

        if op in {"add", "sub", "mul", "div", "mod", "pow"}:
            l = self._eval(expr["left"], env, depth)
            r = self._eval(expr["right"], env, depth)
            if op == "add":
                res = l + r
            elif op == "sub":
                res = l - r
            elif op == "mul":
                res = l * r
            elif op == "div":
                if r == 0:
                    raise AILangRuntimeError("Division by zero")
                res = l // r if isinstance(l, int) else l / r
            elif op == "mod":
                if r == 0:
                    raise AILangRuntimeError("Modulo by zero")
                res = l % r
            else:  # pow
                res = l**r
                if isinstance(l, int) and r < 0:
                    raise AILangRuntimeError("Negative exponent for Int pow")
            if isinstance(res, float) and (math.isnan(res) or math.isinf(res)):
                raise AILangRuntimeError("Numeric overflow or NaN")
            return res

        if op == "abs":
            return abs(self._eval(expr["arg"], env, depth))

        if op == "to_float":
            return float(self._eval(expr["arg"], env, depth))

        if op == "to_int":
            return int(self._eval(expr["arg"], env, depth))

        if op == "str_concat":
            return "".join(self._eval(a, env, depth) for a in expr["args"])

        if op == "str_len":
            return len(self._eval(expr["arg"], env, depth))

        if op == "str_upper":
            return self._eval(expr["arg"], env, depth).upper()

        if op == "str_lower":
            return self._eval(expr["arg"], env, depth).lower()

        if op == "str_slice":
            s = self._eval(expr["str"], env, depth)
            start = self._eval(expr["start"], env, depth)
            end = self._eval(expr["end"], env, depth)
            if start < 0 or end < start or end > len(s):
                raise AILangRuntimeError(
                    f"String slice out of bounds: [{start}:{end}] for len={len(s)}"
                )
            return s[start:end]

        if op == "str_contains":
            return self._eval(expr["sub"], env, depth) in self._eval(expr["str"], env, depth)

        if op == "str_replace":
            s = self._eval(expr["str"], env, depth)
            old = self._eval(expr["old"], env, depth)
            new = self._eval(expr["new"], env, depth)
            return s.replace(old, new)

        if op in {"int_to_str", "float_to_str"}:
            return str(self._eval(expr["arg"], env, depth))

        if op == "eq":
            return self._eval(expr["left"], env, depth) == self._eval(expr["right"], env, depth)

        if op == "neq":
            return self._eval(expr["left"], env, depth) != self._eval(expr["right"], env, depth)

        if op == "lt":
            return self._eval(expr["left"], env, depth) < self._eval(expr["right"], env, depth)

        if op == "lte":
            return self._eval(expr["left"], env, depth) <= self._eval(expr["right"], env, depth)

        if op == "gt":
            return self._eval(expr["left"], env, depth) > self._eval(expr["right"], env, depth)

        if op == "gte":
            return self._eval(expr["left"], env, depth) >= self._eval(expr["right"], env, depth)

        if op == "and":
            return bool(self._eval(expr["left"], env, depth) and self._eval(expr["right"], env, depth))

        if op == "or":
            return bool(self._eval(expr["left"], env, depth) or self._eval(expr["right"], env, depth))

        if op == "not":
            return not self._eval(expr["arg"], env, depth)

        if op == "if":
            if self._eval(expr["cond"], env, depth):
                return self._eval(expr["then"], env, depth)
            return self._eval(expr["else"], env, depth)

        if op == "seq":
            val = None
            for step in expr["steps"]:
                val = self._eval(step, env, depth)
            return val

        if op == "call":
            args = [self._eval(a, env, depth) for a in expr.get("args", [])]
            return self.call_function(expr["fn"], args, depth + 1)

        if op == "print":
            msg = self._eval(expr["arg"], env, depth)
            if self.capture_output:
                self.outputs.append(msg)
            else:
                print(msg)
            return True

        raise AILangRuntimeError(f"Unsupported op '{op}'")


def load_program(path: Path) -> dict[str, Any]:
    with path.open("r", encoding="utf-8") as f:
        return json.load(f)


def main() -> int:
    parser = argparse.ArgumentParser(description="AILang v0.1 Validator & Interpreter")
    parser.add_argument("command", choices=["check", "test", "run"], help="Action to perform")
    parser.add_argument("file", type=Path, help="Path to .ail.json program")
    args = parser.parse_args()

    try:
        program = load_program(args.file)
        TypeChecker(program).validate()
        print(f"[CHECK] OK: {args.file.name}")

        if args.command == "check":
            return 0

        interp = Interpreter(program)
        test_results = interp.run_tests()
        failed = [t for t in test_results if not t["passed"]]
        for t in test_results:
            status = "PASS" if t["passed"] else "FAIL"
            print(f"[TEST] {status}: {t['name']} (actual={t['actual']!r}, expected={t['expected']!r})")
        if failed:
            return 1

        if args.command == "test":
            return 0

        entry = program.get("entry")
        if entry:
            res = interp.call_function(entry, [])
            print(f"[RUN] {entry}() => {res!r}")
        return 0
    except (AILangError, json.JSONDecodeError, OSError) as exc:
        print(f"[ERROR] {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
