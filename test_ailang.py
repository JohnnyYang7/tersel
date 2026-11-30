#!/usr/bin/env python3
"""Unit tests for AILang validator and interpreter."""

import unittest
from pathlib import Path

from ailang import (
    AILangContractError,
    AILangRuntimeError,
    AILangValidationError,
    Interpreter,
    TypeChecker,
    load_program,
)


def _minimal_program(fn_body: dict, returns: str = "Int", params=None, effects=None, pre=None, post=None):
    return {
        "ailang_version": "0.1",
        "module": "test_mod",
        "functions": {
            "f": {
                "params": params or [],
                "returns": returns,
                "effects": effects or [],
                "pre": pre or [],
                "post": post or [],
                "body": fn_body,
            }
        },
        "tests": [],
    }


class TestAILang(unittest.TestCase):
    def test_demo_program_passes(self) -> None:
        demo_path = Path(__file__).parent / "examples" / "math_and_text.ail.json"
        prog = load_program(demo_path)
        TypeChecker(prog).validate()
        interp = Interpreter(prog, capture_output=True)
        results = interp.run_tests()
        self.assertTrue(all(r["passed"] for r in results))
        out = interp.call_function("main", [])
        self.assertIn("AILANG_DEMO | fact=120", out)
        self.assertEqual(len(interp.outputs), 1)

    def test_rejects_implicit_int_float_mix(self) -> None:
        prog = _minimal_program(
            {
                "op": "add",
                "left": {"op": "lit", "type": "Int", "value": 1},
                "right": {"op": "lit", "type": "Float", "value": 2.0},
            },
            returns="Float",
        )
        with self.assertRaises(AILangValidationError):
            TypeChecker(prog).validate()

    def test_rejects_io_effect_in_pure_function(self) -> None:
        prog = _minimal_program(
            {"op": "print", "arg": {"op": "lit", "type": "Str", "value": "hi"}},
            returns="Bool",
            effects=[],
        )
        with self.assertRaises(AILangValidationError):
            TypeChecker(prog).validate()

    def test_enforces_precondition(self) -> None:
        prog = _minimal_program(
            {"op": "var", "name": "x"},
            returns="Int",
            params=[{"name": "x", "type": "Int"}],
            pre=[{"op": "gt", "left": {"op": "var", "name": "x"}, "right": {"op": "lit", "type": "Int", "value": 0}}],
        )
        TypeChecker(prog).validate()
        interp = Interpreter(prog)
        self.assertEqual(interp.call_function("f", [5]), 5)
        with self.assertRaises(AILangContractError):
            interp.call_function("f", [-1])

    def test_enforces_postcondition(self) -> None:
        prog = _minimal_program(
            {"op": "sub", "left": {"op": "var", "name": "x"}, "right": {"op": "lit", "type": "Int", "value": 10}},
            returns="Int",
            params=[{"name": "x", "type": "Int"}],
            post=[{"op": "gte", "left": {"op": "var", "name": "result"}, "right": {"op": "lit", "type": "Int", "value": 0}}],
        )
        TypeChecker(prog).validate()
        interp = Interpreter(prog)
        with self.assertRaises(AILangContractError):
            interp.call_function("f", [3])

    def test_guards_division_by_zero_and_bad_slice(self) -> None:
        div_prog = _minimal_program(
            {
                "op": "div",
                "left": {"op": "lit", "type": "Int", "value": 10},
                "right": {"op": "lit", "type": "Int", "value": 0},
            },
            returns="Int",
        )
        TypeChecker(div_prog).validate()
        with self.assertRaises(AILangRuntimeError):
            Interpreter(div_prog).call_function("f", [])

        slice_prog = _minimal_program(
            {
                "op": "str_slice",
                "str": {"op": "lit", "type": "Str", "value": "abc"},
                "start": {"op": "lit", "type": "Int", "value": -1},
                "end": {"op": "lit", "type": "Int", "value": 2},
            },
            returns="Str",
        )
        TypeChecker(slice_prog).validate()
        with self.assertRaises(AILangRuntimeError):
            Interpreter(slice_prog).call_function("f", [])


if __name__ == "__main__":
    unittest.main()
