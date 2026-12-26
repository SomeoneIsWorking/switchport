package io.github.someoneisworking.cardtrial;

import java.io.File;
import java.io.FileWriter;
import java.io.IOException;
import java.nio.file.Files;

/** The report as a file, written line by line: a driver that ends the program leaves the lines up to there. */
final class Report {
    private static final String END = "End of the trial";
    private final File file;

    Report(File folder) {
        file = new File(folder, "report.txt");
    }

    /** An earlier run's lines when it did not reach the end, else nothing. */
    String unfinished() throws IOException {
        if (!file.exists()) {
            return "";
        }
        String text = new String(Files.readAllBytes(file.toPath()));
        return text.contains(END) ? "" : text;
    }

    void clear() throws IOException {
        new FileWriter(file, false).close();
    }

    void add(String line) throws IOException {
        try (FileWriter writer = new FileWriter(file, true)) {
            writer.write(line + "\n");
        }
    }
}
