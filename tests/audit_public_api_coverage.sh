#!/usr/bin/env bash
# Static public-API reference audit. Run from the repository root with:
#   bash tests/audit_public_api_coverage.sh
#
# This is intentionally a reference audit, not a claim of behavioral coverage.
# A function counts as referenced when its exact public name appears in a C test.

set -euo pipefail

project_root="${1:-.}"
headers=(core json http gw model client)
inventory="$(mktemp)"
references="$(mktemp)"
reference_counts="$(mktemp)"
trap 'rm -f "$inventory" "$inventory.area" "$references" "$reference_counts"' EXIT

extract_functions() {
    perl -0777 -ne '
        while (/\b(dc_[A-Za-z0-9_]+)\s*\([^;{}]*\)\s*;/sg) {
            print "$1\n";
        }
    ' "$@" | sort -u
}

header_files=()
for area in "${headers[@]}"; do
    while IFS= read -r file; do
        header_files+=("$file")
    done < <(find "$project_root/$area" -maxdepth 1 -type f -name '*.h' -print | sort)
done
extract_functions "${header_files[@]}" > "$inventory"

# Extract the test-side symbol set once. The earlier per-function rg loop made
# a full audit perform well over a thousand recursive searches.
{
    rg -o --no-filename '\bdc_[A-Za-z0-9_]+\b' "$project_root/tests" \
        --glob '*.[ch]' || true
} | sort | uniq -c > "$reference_counts"
awk '{ print $2 }' "$reference_counts" > "$references"

count_referenced() {
    local list_file="$1"
    comm -12 "$list_file" "$references" | wc -l
}

total="$(wc -l < "$inventory")"
referenced="$(count_referenced "$inventory")"
read -r single_reference multiple_references < <(
    awk '
        NR == FNR { public[$1] = 1; next }
        ($2 in public) {
            if ($1 == 1) single++;
            else if ($1 >= 2) multiple++;
        }
        END { print single + 0, multiple + 0 }
    ' "$inventory" "$reference_counts"
)
printf 'Public API reference audit\n'
printf '  total declarations: %s\n' "$total"
printf '  referenced in C tests: %s\n' "$referenced"
printf '  unreferenced: %s\n\n' "$((total - referenced))"
printf '  referenced exactly once: %s\n' "$single_reference"
printf '  referenced at least twice: %s\n\n' "$multiple_references"

printf '%-10s %8s %12s %12s\n' 'area' 'total' 'referenced' 'unreferenced'
for area in "${headers[@]}"; do
    find "$project_root/$area" -maxdepth 1 -type f -name '*.h' -print0 |
        sort -z |
        xargs -0 perl -0777 -ne '
            while (/\b(dc_[A-Za-z0-9_]+)\s*\([^;{}]*\)\s*;/sg) {
                print "$1\n";
            }
        ' | sort -u > "$inventory.area"
    area_total="$(wc -l < "$inventory.area")"
    area_referenced="$(count_referenced "$inventory.area")"
    printf '%-10s %8s %12s %12s\n' "$area" "$area_total" "$area_referenced" \
        "$((area_total - area_referenced))"
done

printf '\nUnreferenced public functions:\n'
comm -23 "$inventory" "$references" | sed 's/^/  /'

printf '\nPublic functions referenced exactly once (manual depth review required):\n'
awk '
    NR == FNR { public[$1] = 1; next }
    $1 == 1 && ($2 in public) { print "  " $2 }
' "$inventory" "$reference_counts" | sort

# The two va_list entry points can only be called after a variadic adapter has
# created a valid va_list. Each adapter is exercised repeatedly even though the
# public entry point appears once in the adapter body.
unexpected_single_count="$(
    awk '
        NR == FNR { public[$1] = 1; next }
        $1 == 1 && ($2 in public) &&
        $2 != "dc_string_vprintf" &&
        $2 != "dc_string_append_vprintf" { unexpected++ }
        END { print unexpected + 0 }
    ' "$inventory" "$reference_counts"
)"

if (( referenced != total )); then
    printf '\nAudit gate: FAIL — at least one public function is unreferenced.\n' >&2
    exit 1
fi
if (( unexpected_single_count != 0 )); then
    printf '\nAudit gate: FAIL — at least one public function has only one test reference.\n' >&2
    exit 1
fi

printf '\nAudit gate: PASS — every public function is referenced; non-va_list APIs have multiple references.\n'
