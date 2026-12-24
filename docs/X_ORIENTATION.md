# Why a bull’s sire can affect the order of his X haplotypes

A bull gets his X chromosome from his dam. Yet in FindHap v3, a match with his **sire** can reverse the order of two haplotypes reported for an X-specific segment. If the sire is missing from the pedigree, the same calculation can read outside the program’s table of haplotypes.

TurboHap v1.10.0 adds `--x-orientation=corrected` to keep both comparisons on the dam’s side. The default genome-wide analysis keeps the original ordering rule and handles a missing sire safely. Chromosome-by-chromosome analysis applies the correction automatically.

## Why are there two rows for a bull’s X?

On most chromosomes a bull inherits one copy from each parent. He also has two copies of the **pseudoautosomal region**, the stretch shared by X and Y. In the **X-specific region** he has just one copy, from his dam. [X inheritance in cattle](https://academic.oup.com/jas/article/99/5/skab070/6157006)

FindHap uses two rows per animal in `hap.found` across the whole map. Each row holds the number of the **haplotype**, or stretch of DNA, assigned to each segment. Sometimes the program has two different assignments for a male’s X-specific segment and both match his dam. It must then decide which assignment to put first. That decision is called **orientation**.

![Bull 4 gets a Y from sire 2 and an X from dam 3. Both rows in the file hold haplotype 1 for the first X segment. For the second segment the rows hold 1 and 2, both of which match the dam.](assets/x_orientation_family.svg)

We created this four-animal example by giving bull 4 calls of **AA** at every marker on the first X segment and **AB** at every marker on the second. The AB calls suggest two different alleles where a bull normally has just one. We chose them to expose the ambiguity. The two rows are part of the file format. The bull still has only one X chromosome.

## Where the sire enters the calculation

During the initial match, FindHap v3 compares both assignments with the dam. When it returns to order the pair, it looks at the neighbouring segments for a clue. In our example the first X segment points to the **first haplotype of the parent being checked**. The two rules look up different parents.

- **Legacy ordering** goes back to the recorded sire for the first comparison. His first haplotype at this segment is number 2. The program moves 2 to the top row.
- **Corrected ordering** keeps using the dam. Her first haplotype is number 1, so 1 stays on top. Both rules use the dam for the second comparison.

![In the legacy calculation the two rows cross, producing 2 then 1 in hap.found and ?1 then ?1 in hap.inherit. Corrected ordering keeps 1 then 2, with codes ?1 then ?2.](assets/x_orientation_order.svg)

Why does the legacy result say `?1` twice? The numbers in `hap.found` identify haplotypes within a segment. The numbers in `hap.inherit` refer to a **position in a parent’s pair**. In the legacy result, haplotype 2 is first in the sire’s pair and haplotype 1 is first in the dam’s pair. In the corrected result, the two rows refer to the dam’s first and second haplotypes.

In this example, three of the ten files changed. The order changed in `hap.found` and `haplotypes.txt`, and the second code changed in `hap.inherit`. The genotype calls in `genotypes.filled` stayed the same.

## What if ambiguity occurs more than once?

An informative segment can separate two ambiguous regions on the same X chromosome. FindHap v3 finds the first consecutive group of ambiguous segments and stops after ordering it. A later group can therefore retain `??` even when its neighbour provides a clue.

With `--x-orientation=corrected`, TurboHap now returns to find **each** later group for a male's X-specific chromosome. It uses the dam for both comparisons in every group. The diagram shows a known-sire example with three segments; the entries are the two rows of `hap.inherit`. In the corrected row, `?1` and `?2` identify which of the dam's two haplotypes matched. The `Y` in the middle is the normal second-row marker for a resolved male X segment.

![In a three-segment X example, GNU and legacy ordering leave the third segment unresolved. Corrected ordering resolves both separated ambiguous regions using the dam.](assets/x_orientation_multiple_blocks.svg)

The whole-genome default retains FindHap's first-group behaviour for compatibility. Chromosome processing enables the corrected rule automatically. This additional correction can change inheritance codes and, when a swap is indicated, the order of assignments.

## What if the sire is unknown?

The pedigree records an unknown sire as zero. The [FindHap v3 source](https://www.ars.usda.gov/northeast-area/beltsville-md-barc/beltsville-agricultural-research-center/agil/aip/software/findhap/) can then look up animal zero in a table that starts at animal one. With array bounds checking switched on, GNU Fortran stopped at that lookup. Without the check, a run can finish and use an unrelated value. There is no reliable result to reproduce for that lookup.

TurboHap skips the missing sire’s haplotype lookup. In legacy mode an unknown sire gives no match. In corrected mode the program checks the dam. In a second example we removed the sire from bull 4’s pedigree and gave him just one X segment. With no neighbour to suggest a swap, **only the inheritance code changed**.

| Ordering rule | Haplotype numbers in `hap.found` | Codes in `hap.inherit` |
| --- | --- | --- |
| Legacy, unknown sire | 1 then 2 | `?2` then `?2` |
| Corrected, dam for both rows | 1 then 2 | `?1` then `?2` |

The first `?2` in the legacy result is the code the program writes when the first comparison fails. It provides no evidence that the bull inherited X-specific DNA from his sire.

## How we checked the correction

We tested 16 small examples with 64 markers per segment. We varied whether the map included an autosome, whether the sire was recorded and whether a neighbouring X segment supplied a clue on the left, on the right or on neither side. We also included a control where the two assignments agreed.

With bounds checking enabled, the original Fortran stopped at the missing-sire lookup in six examples. In the other ten examples, the default genome-wide runs in Standard and LM matched all ten FindHap files byte for byte. We then changed only the final ordering comparisons in a separate copy of the Fortran program to use the same parents as the initial match. **Corrected TurboHap matched all ten files in all 16 examples in both modes.** These examples establish what the correction changes. Measuring how often it matters, or how it affects imputation accuracy, would require representative data.

We also tested two or three separated ambiguous groups, including groups spanning two segments. These cases cover known and missing sires, Standard and LM, fresh runs and prior updates, and both processing scopes. In the tests, corrected mode resolved every group while the whole-genome legacy default retained its first-group behaviour. The new multiple-group rule is a TurboHap correction; its outputs are not expected to match GNU FindHap on those cases.

## Which option should I use?

The [X progeny correction introduced in v1.6.0](X_PROGENY.md) addresses a different question. It changes how evidence from calves is scored when reconstructing an ungenotyped bull. The ordering correction described here acts after haplotypes have been assigned.

| Aim | Option for Standard or LM |
| --- | --- |
| Keep both legacy rules in a genome-wide analysis | Use the default command with no X options. |
| Correct the ordering of ambiguous male X assignments, including separated groups | `--x-orientation=corrected` |
| Correct only the scoring of evidence from offspring | `--x-progeny=corrected` |
| Apply both corrections genome-wide | `--x-corrections` |
| Analyse and report chromosomes separately | `--processing-scope=chromosome` enables both corrections automatically and applies coverage and quality filters separately for each chromosome. |

[Commands and examples](USAGE.md#enabling-both-x-corrections) · [Chromosome processing](USAGE.md#processing-each-chromosome-independently) · [Output compatibility](COMPATIBILITY.md)
