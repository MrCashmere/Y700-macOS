# SPDX-License-Identifier: BSD-2-Clause-Patent
# Origin: yzddmr6/onepluspad-2pro-macos 18df90662910bead97be1ca9920b31276260ad6a, userland/metal/compiler/compiler.cpp
# Copyright (c) 2026 yzddmr6 and contributors.
"""Build a separate test entry from the staged compiler, leaving the plug-in and translate() intact."""


def selected_nir(metal, work):
    text = (metal/'compiler/compiler.cpp').read_text()
    start = text.index('Compiler::Compiler(')
    method = text.index('std::variant<std::vector<uint8_t>, std::string> Compiler::compile(')
    text = text[:start] + text[method:]
    # Keep the actual candidate comparison. The snapshot moves with the winning Reply.
    for old, new in [
        ('struct Compiler::State {', 'struct Selection {\n    Snapshot selected;'),
        ('Compiler::compile(', 'compileSelected(Selection *state, '),
        ('        unsigned privateAccesses;', '        unsigned privateAccesses;\n        Snapshot nir;'),
        ('        reply.privateAccesses = state->generator.generate(',
         '        if (stages.size() == 1) nir_serialize(&reply.nir.bytes, stages.front(), false);\n'
         '        reply.privateAccesses = state->generator.generate('),
        ('    return std::move(reply.bytes);', '    state->selected = std::move(reply.nir);\n    return std::move(reply.bytes);'),
    ]:
        if text.count(old) != 1:
            raise ValueError('unexpected compiler source at ' + old)
        text = text.replace(old, new)
    (work/'SelectedCompiler.inc').write_text(text)
