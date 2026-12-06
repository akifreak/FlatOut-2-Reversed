// Ghidra headless script: DumpNames.java <out.tsv>
// One line per function: address, name, source type, size, first 16 bytes (hex).
// The bytes let tools/recomp/names.py check the database against the exe being lifted.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.mem.MemoryAccessException;
import java.io.PrintWriter;

public class DumpNames extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        try (PrintWriter out = new PrintWriter(args[0])) {
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
            while (it.hasNext()) {
                Function f = it.next();
                byte[] b = new byte[16];
                StringBuilder hex = new StringBuilder();
                try {
                    int n = currentProgram.getMemory().getBytes(f.getEntryPoint(), b);
                    for (int i = 0; i < n; i++) hex.append(String.format("%02x", b[i] & 0xff));
                } catch (MemoryAccessException e) { }
                out.printf("%08x\t%s\t%s\t%d\t%s%n", f.getEntryPoint().getOffset(), f.getName(),
                    f.getSymbol().getSource(), f.getBody().getNumAddresses(), hex);
            }
        }
    }
}
