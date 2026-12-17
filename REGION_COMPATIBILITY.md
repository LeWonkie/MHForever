# Regional evidence

| Release | Prepared SHA-1 from manifest | Evidence this run |
|---|---|---|
| ULES01213 EU | 04b60ee797bd628faa0525ebd52186fa05967963 | Skadi maps and host compile. No matching guest verified here. |
| ULUS10391 US | 540fa53711ccd3a500a2ff01a71946406085a627 | Host compile and regional tests only. |
| ULJM05500 JP | 988baded88caa3487797fdef0d71d2095de3ec52 | Host compile and regional tests only. |
| ULJM05500-FUC | 2eeca67c5daa63a7bcfac0d56fc9aa23a090fa5e | Local ELF SHA-1 matched. Motion checks and 99 existing ELF predicates from fuc-reload.mjs passed. No live calls. |
| Unmapped | none | Synthetic header with missing symbols. Host compiled and guest bridge rejected unsupported paths. |

The FUC map is carried forward from phase 1b. Existing lobby overlay evidence was not re-extracted. The ELF checks exclude lobby predicates. No new regional addresses were inferred from another build. EU-specific kitchen and equipment cannot be enabled on FUC by substituting the disc ID.

Port order after EU validation is US, JP and FUC. Require a matching authorized copy, executable size and digest, overlay identity, function and call-site signatures, manager layout, ownership evidence and disposable runtime tests before adding each mapping.
