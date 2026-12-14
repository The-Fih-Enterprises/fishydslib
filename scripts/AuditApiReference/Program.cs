using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace FishyDsLib.AuditApiReference;

internal static class Program
{
    private static readonly string[] PublicHeaderDirs = ["client", "core", "gw", "http", "json", "model"];
    private static readonly HashSet<string> InternalHeaders = new(StringComparer.Ordinal)
    {
        "core/dc_platform.h"
    };

    private static readonly Regex BlockCommentRegex = new(@"/\*.*?\*/", RegexOptions.Singleline | RegexOptions.Compiled);
    private static readonly Regex LineCommentRegex = new(@"//[^\n]*", RegexOptions.Compiled);
    private static readonly Regex PreprocessorRegex = new(@"^[ \t]*#[^\n]*(?:\\\n[^\n]*)*", RegexOptions.Multiline | RegexOptions.Compiled);
    private static readonly Regex WhitespaceRegex = new(@"\s+", RegexOptions.Compiled);
    private static readonly Regex DeclNameRegex = new(@"\b(dc_[A-Za-z0-9_]+)\s*\(", RegexOptions.Compiled);
    private static readonly Regex SourceDefRegex = new(@"^(?!static\b)(?:[A-Za-z_][A-Za-z0-9_]*[ \t*]+)+(?<name>dc_[A-Za-z0-9_]+)\s*\(", RegexOptions.Compiled);
    private static readonly Regex StaticInlinePrefixRegex = new(@"^(?:static\s+)?inline\s+", RegexOptions.Compiled);
    private static readonly Regex CodeSpanRegex = new(@"`([^`]+)`", RegexOptions.Compiled);
    private static readonly Regex FullCallRegex = new(@"^(dc_[A-Za-z0-9_]+)\s*\(.*\)$", RegexOptions.Compiled);
    private static readonly Regex TableSymbolRegex = new(@"\bdc_[A-Za-z0-9_]+\b", RegexOptions.Compiled);
    private static readonly Regex DocCallRegex = new(@"`(dc_[A-Za-z0-9_]+)\s*\(", RegexOptions.Compiled);

    private sealed record Declaration(
        [property: JsonPropertyName("header")] string Header,
        [property: JsonPropertyName("line")] int Line,
        [property: JsonPropertyName("name")] string Name,
        [property: JsonPropertyName("signature")] string Signature);

    private sealed record SourceDefinition(
        [property: JsonPropertyName("source")] string Source,
        [property: JsonPropertyName("line")] int Line,
        [property: JsonPropertyName("name")] string Name);

    private sealed record SignatureMismatch(
        [property: JsonPropertyName("line")] int Line,
        [property: JsonPropertyName("name")] string Name,
        [property: JsonPropertyName("documented")] string Documented,
        [property: JsonPropertyName("declared")] string Declared);

    private sealed record AuditReport(
        [property: JsonPropertyName("declaration_count")] int DeclarationCount,
        [property: JsonPropertyName("documented_declaration_count")] int DocumentedDeclarationCount,
        [property: JsonPropertyName("missing")] List<Declaration> Missing,
        [property: JsonPropertyName("source_definition_count")] int SourceDefinitionCount,
        [property: JsonPropertyName("source_without_public_header")] List<SourceDefinition> SourceWithoutPublicHeader,
        [property: JsonPropertyName("public_declarations_without_source")] List<string> PublicDeclarationsWithoutSource,
        [property: JsonPropertyName("stale_documented_calls")] List<string> StaleDocumentedCalls,
        [property: JsonPropertyName("signature_mismatches")] List<SignatureMismatch> SignatureMismatches,
        [property: JsonPropertyName("return_mismatches")] List<SignatureMismatch> ReturnMismatches);

    private sealed record TableSignature(int Line, string Name, string Signature, string? DocumentedReturn);

    public static int Main(string[] args)
    {
        string? rootArg = null;
        string? referenceArg = null;
        bool includeInternal = false;
        bool emitJson = false;

        for (int i = 0; i < args.Length; i++)
        {
            switch (args[i])
            {
                case "--help":
                case "-h":
                    PrintUsage();
                    return 0;
                case "--root":
                    if (i + 1 >= args.Length)
                    {
                        Console.Error.WriteLine("Error: --root requires a path argument.");
                        return 2;
                    }
                    rootArg = args[++i];
                    break;
                case "--reference":
                    if (i + 1 >= args.Length)
                    {
                        Console.Error.WriteLine("Error: --reference requires a path argument.");
                        return 2;
                    }
                    referenceArg = args[++i];
                    break;
                case "--include-internal":
                    includeInternal = true;
                    break;
                case "--json":
                    emitJson = true;
                    break;
                default:
                    Console.Error.WriteLine($"Error: unknown argument '{args[i]}'.");
                    PrintUsage();
                    return 2;
            }
        }

        string root = ResolveRepoRoot(rootArg);
        string referencePath = Path.GetFullPath(
            referenceArg ?? Path.Combine(root, "FishyDsLib-API-Reference.mdx"));

        if (!File.Exists(referencePath))
        {
            Console.Error.WriteLine($"Error: MDX reference not found at '{referencePath}'.");
            return 2;
        }

        string documentation = ReadNormalizedUtf8(referencePath);
        List<Declaration> declarations = CollectDeclarations(root, includeInternal);
        List<Declaration> allDeclarations = CollectDeclarations(root, includeInternal: true);
        List<SourceDefinition> sourceDefinitions = CollectSourceDefinitions(root);
        HashSet<string> documentedNames = DocumentedTableNames(documentation);

        HashSet<string> declarationNames = declarations.Select(d => d.Name).ToHashSet(StringComparer.Ordinal);
        HashSet<string> allDeclarationNames = allDeclarations.Select(d => d.Name).ToHashSet(StringComparer.Ordinal);
        HashSet<string> internalNames = new(allDeclarationNames, StringComparer.Ordinal);
        internalNames.ExceptWith(declarationNames);
        HashSet<string> sourceDefinitionNames = sourceDefinitions.Select(d => d.Name).ToHashSet(StringComparer.Ordinal);

        Dictionary<string, Declaration> declarationsByName = new(StringComparer.Ordinal);
        foreach (Declaration decl in declarations)
        {
            declarationsByName.TryAdd(decl.Name, decl);
        }

        List<Declaration> missing = declarations
            .Where(d => !documentedNames.Contains(d.Name))
            .ToList();

        List<SourceDefinition> sourceWithoutHeader = sourceDefinitions
            .Where(d => !declarationNames.Contains(d.Name) && !internalNames.Contains(d.Name))
            .ToList();

        HashSet<string> nonInlineDeclarationNames = declarations
            .Where(d => !d.Signature.StartsWith("static inline ", StringComparison.Ordinal))
            .Select(d => d.Name)
            .ToHashSet(StringComparer.Ordinal);

        List<string> declarationsWithoutSource = nonInlineDeclarationNames
            .Where(name => !sourceDefinitionNames.Contains(name))
            .OrderBy(name => name, StringComparer.Ordinal)
            .ToList();

        HashSet<string> documentedCalls = new(StringComparer.Ordinal);
        foreach (Match match in DocCallRegex.Matches(documentation))
        {
            documentedCalls.Add(match.Groups[1].Value);
        }

        List<string> stale = documentedCalls
            .Where(name => !declarationNames.Contains(name))
            .OrderBy(name => name, StringComparer.Ordinal)
            .ToList();

        List<SignatureMismatch> signatureMismatches = [];
        List<SignatureMismatch> returnMismatches = [];

        foreach (TableSignature entry in DocumentedTableSignatures(documentation))
        {
            if (!declarationsByName.TryGetValue(entry.Name, out Declaration? declaration))
            {
                continue;
            }

            if (!string.Equals(
                    CanonicalCall(entry.Signature, entry.Name),
                    CanonicalCall(declaration.Signature, entry.Name),
                    StringComparison.Ordinal))
            {
                signatureMismatches.Add(new SignatureMismatch(
                    entry.Line,
                    entry.Name,
                    entry.Signature,
                    declaration.Signature));
            }

            if (entry.DocumentedReturn is not null)
            {
                string actualReturn = DeclarationReturnType(declaration);
                string docReturnCompact = WhitespaceRegex.Replace(entry.DocumentedReturn, string.Empty);
                if (!string.Equals(docReturnCompact, actualReturn, StringComparison.Ordinal))
                {
                    returnMismatches.Add(new SignatureMismatch(
                        entry.Line,
                        entry.Name,
                        entry.DocumentedReturn,
                        actualReturn));
                }
            }
        }

        bool hasIssues =
            missing.Count > 0 ||
            sourceWithoutHeader.Count > 0 ||
            declarationsWithoutSource.Count > 0 ||
            stale.Count > 0 ||
            signatureMismatches.Count > 0 ||
            returnMismatches.Count > 0;

        if (emitJson)
        {
            AuditReport report = new(
                DeclarationCount: declarations.Count,
                DocumentedDeclarationCount: declarations.Count - missing.Count,
                Missing: missing,
                SourceDefinitionCount: sourceDefinitions.Count,
                SourceWithoutPublicHeader: sourceWithoutHeader,
                PublicDeclarationsWithoutSource: declarationsWithoutSource,
                StaleDocumentedCalls: stale,
                SignatureMismatches: signatureMismatches,
                ReturnMismatches: returnMismatches);

            JsonSerializerOptions jsonOptions = new() { WriteIndented = true };
            Console.WriteLine(JsonSerializer.Serialize(report, jsonOptions));
            return hasIssues ? 1 : 0;
        }

        Console.WriteLine($"Public function declarations: {declarations.Count}");
        Console.WriteLine($"Documented by symbol name:    {declarations.Count - missing.Count}");
        Console.WriteLine($"Undocumented declarations:    {missing.Count}");
        if (missing.Count > 0)
        {
            string currentHeader = string.Empty;
            foreach (Declaration item in missing)
            {
                if (!string.Equals(item.Header, currentHeader, StringComparison.Ordinal))
                {
                    currentHeader = item.Header;
                    Console.WriteLine();
                    Console.WriteLine(currentHeader);
                }
                Console.WriteLine($"  {item.Line,4}: {item.Signature}");
            }
        }

        int publicSourceCount = sourceDefinitions.Count(d => declarationNames.Contains(d.Name));
        int excludedInternalCount = sourceDefinitions.Count(d => internalNames.Contains(d.Name));
        Console.WriteLine();
        Console.WriteLine($"Public C source definitions: {publicSourceCount}");
        Console.WriteLine($"Excluded internal definitions: {excludedInternalCount}");
        Console.WriteLine($"Source definitions without public headers: {sourceWithoutHeader.Count}");
        foreach (SourceDefinition item in sourceWithoutHeader)
        {
            Console.WriteLine($"  {item.Source}:{item.Line}: {item.Name}");
        }
        Console.WriteLine($"Public declarations without C definitions: {declarationsWithoutSource.Count}");
        foreach (string name in declarationsWithoutSource)
        {
            Console.WriteLine($"  {name}");
        }

        Console.WriteLine();
        Console.WriteLine($"Stale documented calls:       {stale.Count}");
        foreach (string name in stale)
        {
            Console.WriteLine($"  {name}");
        }

        Console.WriteLine();
        Console.WriteLine($"Explicit signature mismatches: {signatureMismatches.Count}");
        foreach (SignatureMismatch mismatch in signatureMismatches)
        {
            Console.WriteLine($"  MDX line {mismatch.Line}: {mismatch.Documented}");
            Console.WriteLine($"    header: {mismatch.Declared}");
        }

        Console.WriteLine();
        Console.WriteLine($"Explicit return-type mismatches: {returnMismatches.Count}");
        foreach (SignatureMismatch mismatch in returnMismatches)
        {
            Console.WriteLine(
                $"  MDX line {mismatch.Line}: {mismatch.Name} documents {mismatch.Documented}; " +
                $"header declares {mismatch.Declared}");
        }

        return hasIssues ? 1 : 0;
    }

    private static void PrintUsage()
    {
        Console.WriteLine("Usage: AuditApiReference [--root <dir>] [--reference <mdx>] [--include-internal] [--json]");
    }

    private static string ResolveRepoRoot(string? explicitRoot)
    {
        if (!string.IsNullOrWhiteSpace(explicitRoot))
        {
            return Path.GetFullPath(explicitRoot);
        }

        // Walk upward from current directory or executable base directory to find FishyDsLib-API-Reference.mdx
        foreach (string start in new[] { Directory.GetCurrentDirectory(), AppContext.BaseDirectory })
        {
            DirectoryInfo? dir = new(start);
            while (dir is not null)
            {
                if (File.Exists(Path.Combine(dir.FullName, "FishyDsLib-API-Reference.mdx")) &&
                    Directory.Exists(Path.Combine(dir.FullName, "core")))
                {
                    return dir.FullName;
                }
                dir = dir.Parent;
            }
        }

        return Path.GetFullPath(Directory.GetCurrentDirectory());
    }

    private static string ReadNormalizedUtf8(string path)
    {
        string text = File.ReadAllText(path, Encoding.UTF8);
        return text.Replace("\r\n", "\n", StringComparison.Ordinal).Replace("\r", "\n", StringComparison.Ordinal);
    }

    private static string NormalizeRelativePath(string root, string fullPath)
    {
        return Path.GetRelativePath(root, fullPath).Replace('\\', '/');
    }

    private static string StripComments(string source)
    {
        string noBlocks = BlockCommentRegex.Replace(source, match =>
        {
            int newlines = 0;
            foreach (char c in match.Value)
            {
                if (c == '\n') newlines++;
            }
            return newlines == 0 ? string.Empty : new string('\n', newlines);
        });
        return LineCommentRegex.Replace(noBlocks, string.Empty);
    }

    private static List<Declaration> DeclarationsFromHeader(string root, string headerPath)
    {
        string source = StripComments(ReadNormalizedUtf8(headerPath));
        source = PreprocessorRegex.Replace(source, string.Empty);

        List<Declaration> declarations = [];
        int statementStart = 0;
        string relativeHeader = NormalizeRelativePath(root, headerPath);

        for (int idx = 0; idx < source.Length; idx++)
        {
            if (source[idx] != ';')
            {
                continue;
            }

            int statementEnd = idx + 1;
            string statement = source[statementStart..statementEnd];
            int thisStatementStart = statementStart;
            statementStart = statementEnd;

            string compact = WhitespaceRegex.Replace(statement.Trim(), " ");
            if (compact.Length == 0 || compact.Contains("typedef", StringComparison.Ordinal))
            {
                continue;
            }

            Match firstMatch = DeclNameRegex.Match(compact);
            if (!firstMatch.Success)
            {
                continue;
            }

            string name = firstMatch.Groups[1].Value;
            int compactNameOffset = firstMatch.Groups[1].Index;
            int nameOffset = statement.IndexOf(name, StringComparison.Ordinal);
            int absoluteNamePos = thisStatementStart + nameOffset;
            int line = CountNewlines(source, absoluteNamePos + 1) + 1;

            int lastOpenBrace = compact.LastIndexOf('{', compactNameOffset);
            int lastCloseBrace = compact.LastIndexOf('}', compactNameOffset);
            int boundary = Math.Max(lastOpenBrace, lastCloseBrace);

            string candidate = compact[(boundary + 1)..].Trim();
            Match candidateMatch = DeclNameRegex.Match(candidate);
            if (!candidateMatch.Success || candidateMatch.Groups[1].Index <= 0)
            {
                continue;
            }
            int candidateNameIdx = candidateMatch.Groups[1].Index;

            string prefix = candidate[..candidateNameIdx].Trim();
            if (prefix.Length == 0 ||
                prefix.Contains('=', StringComparison.Ordinal) ||
                prefix.Contains('(', StringComparison.Ordinal) ||
                prefix.StartsWith("return", StringComparison.Ordinal) ||
                prefix.StartsWith("if", StringComparison.Ordinal) ||
                prefix.StartsWith("while", StringComparison.Ordinal) ||
                prefix.StartsWith("for", StringComparison.Ordinal))
            {
                continue;
            }

            int braceIdx = candidate.IndexOf('{');
            string declaration = (braceIdx >= 0 ? candidate[..braceIdx] : candidate).Trim();
            if (!declaration.EndsWith(';'))
            {
                declaration += ";";
            }

            declarations.Add(new Declaration(relativeHeader, line, name, declaration));
        }

        return declarations;
    }

    private static int CountNewlines(string text, int endExclusive)
    {
        int limit = Math.Min(endExclusive, text.Length);
        int count = 0;
        for (int i = 0; i < limit; i++)
        {
            if (text[i] == '\n') count++;
        }
        return count;
    }

    private static List<Declaration> CollectDeclarations(string root, bool includeInternal)
    {
        List<Declaration> declarations = [];
        foreach (string directory in PublicHeaderDirs)
        {
            string dirPath = Path.Combine(root, directory);
            if (!Directory.Exists(dirPath)) continue;

            string[] headers = Directory.GetFiles(dirPath, "*.h", SearchOption.TopDirectoryOnly);
            Array.Sort(headers, StringComparer.Ordinal);
            foreach (string header in headers)
            {
                string relative = NormalizeRelativePath(root, header);
                if (!includeInternal && InternalHeaders.Contains(relative))
                {
                    continue;
                }
                declarations.AddRange(DeclarationsFromHeader(root, header));
            }
        }

        declarations.Sort((a, b) =>
        {
            int cmp = StringComparer.Ordinal.Compare(a.Header, b.Header);
            if (cmp != 0) return cmp;
            cmp = a.Line.CompareTo(b.Line);
            if (cmp != 0) return cmp;
            return StringComparer.Ordinal.Compare(a.Name, b.Name);
        });

        return declarations;
    }

    private static List<SourceDefinition> CollectSourceDefinitions(string root)
    {
        List<SourceDefinition> definitions = [];
        foreach (string directory in PublicHeaderDirs)
        {
            string dirPath = Path.Combine(root, directory);
            if (!Directory.Exists(dirPath)) continue;

            string[] sources = Directory.GetFiles(dirPath, "*.c", SearchOption.TopDirectoryOnly);
            Array.Sort(sources, StringComparer.Ordinal);
            foreach (string sourcePath in sources)
            {
                string relative = NormalizeRelativePath(root, sourcePath);
                string[] lines = ReadNormalizedUtf8(sourcePath).Split('\n');
                for (int i = 0; i < lines.Length; i++)
                {
                    Match match = SourceDefRegex.Match(lines[i]);
                    if (match.Success)
                    {
                        definitions.Add(new SourceDefinition(relative, i + 1, match.Groups["name"].Value));
                    }
                }
            }
        }
        return definitions;
    }

    private static int FindCallNameIndex(string text, string name)
    {
        Match m = Regex.Match(text, $@"\b{Regex.Escape(name)}\s*\(");
        return m.Success ? m.Index : text.IndexOf(name, StringComparison.Ordinal);
    }

    private static string CanonicalCall(string text, string name)
    {
        int start = FindCallNameIndex(text, name);
        if (start < 0) return string.Empty;
        int opening = text.IndexOf('(', start + name.Length);
        if (opening < 0) return string.Empty;

        int depth = 0;
        int end = -1;
        for (int i = opening; i < text.Length; i++)
        {
            if (text[i] == '(')
            {
                depth++;
            }
            else if (text[i] == ')')
            {
                depth--;
                if (depth == 0)
                {
                    end = i;
                    break;
                }
            }
        }
        if (end < 0) return string.Empty;
        return WhitespaceRegex.Replace(text[start..(end + 1)], string.Empty);
    }

    private static string DeclarationReturnType(Declaration declaration)
    {
        int nameIdx = FindCallNameIndex(declaration.Signature, declaration.Name);
        if (nameIdx < 0) return string.Empty;
        string prefix = declaration.Signature[..nameIdx].Trim();
        prefix = StaticInlinePrefixRegex.Replace(prefix, string.Empty);
        return WhitespaceRegex.Replace(prefix, string.Empty);
    }

    private static List<TableSignature> DocumentedTableSignatures(string documentation)
    {
        List<TableSignature> signatures = [];
        string[] lines = documentation.Split('\n');
        for (int i = 0; i < lines.Length; i++)
        {
            string line = lines[i];
            if (!line.StartsWith('|')) continue;

            string[] columns = line.Split('|');
            if (columns.Length < 2) continue;

            string firstColumn = columns[1];
            string? documentedReturn = null;
            if (columns.Length >= 5)
            {
                Match retMatch = CodeSpanRegex.Match(columns[3]);
                if (retMatch.Success)
                {
                    documentedReturn = retMatch.Groups[1].Value;
                }
            }

            foreach (Match spanMatch in CodeSpanRegex.Matches(firstColumn))
            {
                string codeSpan = spanMatch.Groups[1].Value;
                Match callMatch = FullCallRegex.Match(codeSpan);
                if (callMatch.Success && !codeSpan.Contains("...", StringComparison.Ordinal))
                {
                    signatures.Add(new TableSignature(i + 1, callMatch.Groups[1].Value, codeSpan, documentedReturn));
                }
            }
        }
        return signatures;
    }

    private static HashSet<string> DocumentedTableNames(string documentation)
    {
        HashSet<string> names = new(StringComparer.Ordinal);
        foreach (string line in documentation.Split('\n'))
        {
            if (!line.StartsWith('|')) continue;
            string[] parts = line.Split('|', 3);
            if (parts.Length < 2) continue;
            foreach (Match match in TableSymbolRegex.Matches(parts[1]))
            {
                names.Add(match.Value);
            }
        }
        return names;
    }
}
