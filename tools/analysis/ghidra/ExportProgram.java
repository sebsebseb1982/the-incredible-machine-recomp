// Exports functions, strings, cross references, disassembly and pseudocode of the
// current program. Output derives from the original executable: keep it local
// (analysis/decompilation/ is git-ignored).
// SPDX-License-Identifier: GPL-3.0-or-later
// @category TIM

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.DataIterator;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.symbol.Reference;

import java.io.File;
import java.io.PrintWriter;
import java.util.ArrayList;
import java.util.List;
import java.util.TreeSet;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.atomic.AtomicInteger;

public class ExportProgram extends GhidraScript {
    private String[] decompileAll(List<Function> functions) throws Exception {
        String[] result = new String[functions.size()];
        ConcurrentLinkedQueue<Integer> queue = new ConcurrentLinkedQueue<>();
        for (int i = 0; i < result.length; i++) {
            queue.add(i);
        }
        List<Thread> threads = new ArrayList<>();
        for (int t = 0; t < 4; t++) {
            Thread thread = new Thread(() -> {
                DecompInterface decompiler = new DecompInterface();
                decompiler.openProgram(currentProgram);
                Integer index;
                while ((index = queue.poll()) != null) {
                    DecompileResults output =
                        decompiler.decompileFunction(functions.get(index), 30, monitor);
                    result[index] = output.decompileCompleted()
                        ? output.getDecompiledFunction().getC()
                        : "/* FAILED: " + output.getErrorMessage() + " */";
                }
                decompiler.dispose();
            });
            thread.start();
            threads.add(thread);
        }
        for (Thread thread : threads) {
            thread.join();
        }
        return result;
    }

    @Override
    public void run() throws Exception {
        File directory = new File(getScriptArgs()[0]);
        List<Function> functions = new ArrayList<>();
        currentProgram.getFunctionManager().getFunctions(true).forEach(functions::add);
        String[] code = decompileAll(functions);

        int failed = 0;
        try (PrintWriter index = new PrintWriter(new File(directory, "functions.tsv"), "UTF-8");
             PrintWriter c = new PrintWriter(new File(directory, "all.c"), "UTF-8");
             PrintWriter asm = new PrintWriter(new File(directory, "all.asm"), "UTF-8")) {
            index.println("entry\tname\tbytes\tcallers");
            for (int i = 0; i < functions.size(); i++) {
                Function function = functions.get(i);
                TreeSet<String> callers = new TreeSet<>();
                for (Reference reference : getReferencesTo(function.getEntryPoint())) {
                    Function caller = getFunctionContaining(reference.getFromAddress());
                    if (caller != null && reference.getReferenceType().isCall()) {
                        callers.add(caller.getEntryPoint().toString());
                    }
                }
                index.println(function.getEntryPoint() + "\t" + function.getName() + "\t"
                    + function.getBody().getNumAddresses() + "\t" + String.join(",", callers));
                if (code[i].startsWith("/* FAILED")) {
                    failed++;
                }
                c.println("//// " + function.getEntryPoint() + " " + function.getName());
                c.println(code[i]);
                asm.println(";;;; " + function.getEntryPoint() + " " + function.getName());
                for (Instruction instruction :
                        currentProgram.getListing().getInstructions(function.getBody(), true)) {
                    asm.println(instruction.getAddress() + "  " + instruction);
                }
            }
        }
        int strings = 0;
        try (PrintWriter output = new PrintWriter(new File(directory, "strings.tsv"), "UTF-8")) {
            DataIterator iterator = currentProgram.getListing().getDefinedData(true);
            while (iterator.hasNext()) {
                Data data = iterator.next();
                if (!data.hasStringValue()) {
                    continue;
                }
                strings++;
                TreeSet<String> users = new TreeSet<>();
                for (Reference reference : getReferencesTo(data.getAddress())) {
                    users.add(reference.getFromAddress().toString());
                }
                output.println(data.getAddress() + "\t" + String.join(",", users) + "\t"
                    + data.getDefaultValueRepresentation());
            }
        }
        println("EXPORT functions=" + functions.size() + " failed=" + failed
            + " strings=" + strings);
    }
}
