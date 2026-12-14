## amc Presence Masks
<a href="#amc-presence-masks"></a>
AMC supports creation of presence masks. A presence mask is a bitset field
which has one bit allocated for each field in the parent struct. A `<field>_Set` function
is created for each field, which assigns the field and flips the corresponding bit in the
presence mask to `1`. A `<field>_PresentQ` function is create, which tests the corresponding bit.
When reading the struct from a tuple, only the fields that were present in the tuple
will have the corresponding bits set (the rest of the fields will have default values).
When printing a struct to a tuple, only the fields that are marked `present` are written out.

AMC pmask creation is controlled with record
[pmaskfld](/txt/ssimdb/dmmeta/README.md#dmmeta-pmaskfld).

Optionally you can use [pmaskfld_member](/txt/ssimdb/dmmeta/README.md#dmmeta-pmaskfld_member)
if you don't want the default behavior of including all fields in the presence mask.

Let's start with an example:

```ssim
dmmeta.ctype  ctype:atf_amc.PmaskU32  comment:"A field controlled by a bitmask."
  dmmeta.pack  ctype:atf_amc.PmaskU32  comment:""
  dmmeta.field  field:atf_amc.PmaskU32.pmask  arg:u32  reftype:Val  dflt:""  comment:""
    dmmeta.pmaskfld  field:atf_amc.PmaskU32.pmask  filter_print:N  comment:""

  dmmeta.field  field:atf_amc.PmaskU32.value   arg:u32  reftype:Val  dflt:""  comment:""
  dmmeta.field  field:atf_amc.PmaskU32.value2  arg:u32  reftype:Val  dflt:""  comment:""
  dmmeta.field  field:atf_amc.PmaskU32.value3  arg:u32  reftype:Val  dflt:""  comment:""
  dmmeta.field  field:atf_amc.PmaskU32.value4  arg:u32  reftype:Val  dflt:""  comment:""
  dmmeta.field  field:atf_amc.PmaskU32.value5  arg:u32  reftype:Val  dflt:""  comment:""
  dmmeta.cfmt  cfmt:atf_amc.PmaskU32.String  printfmt:Tuple  read:Y  print:Y  sep:""  genop:N  comment:""
```

This creates a number of functions for each field in the struct, which look like this:

```c++
// Return true if the field is marked in the presence mask
// func:atf_amc.PmaskU32.value5.PresentQ
bool                 value5_PresentQ(atf_amc::PmaskU32& parent) __attribute__((nothrow));
// Set presence bit for this field in the pmask
// func:atf_amc.PmaskU32.value5.SetPresent
void                 value5_SetPresent(atf_amc::PmaskU32& parent) __attribute__((nothrow));
// Return field's bit number in the pmask
// func:atf_amc.PmaskU32.value5.Present_GetBit
int                  value5_Present_GetBit(atf_amc::PmaskU32& parent) __attribute__((nothrow));
// func:atf_amc.PmaskU32.value5.Set
void                 value5_Set(atf_amc::PmaskU32& parent, u32 rhs) __attribute__((nothrow));
// func:atf_amc.PmaskU32.value5.ReadStrptrMaybe
static bool          value5_ReadStrptrMaybe(atf_amc::PmaskU32 &parent, algo::strptr in_str) __attribute__((nothrow));
```

The presence mask itself gets `<pmask>_FindBit`, the bit of the member that a field
name names, or -1 for a name no member has.  A table row that names a member, as
`serdedb.pqlogical` names a member of the Thrift union `parquet.LogicalType`, reaches
the member's bit through it, and sets or tests the bit with the bitset functions
(`pmask_qSetBit`, `pmask_qGetBit`), with no hand-written function per member.

```c++
// Return the bit in pmask of the member field NAME, or -1 for a name no member has.
// func:atf_amc.PmaskU32.pmask.FindBit
i32                  pmask_FindBit(atf_amc::PmaskU32& parent, algo::strptr name) __attribute__((__warn_unused_result__, nothrow));
```

### Multiple Presence Masks
<a href="#multiple-presence-masks"></a>
Using the example above, we could create an additional presence mask with only 3 fields
as members:

```ssim
  dmmeta.field  field:atf_amc.PmaskU32.nullable  arg:u32  reftype:Val  dflt:""  comment:""
    dmmeta.pmaskfld  field:atf_amc.PmaskU32.nullable  filter_print:N  comment:""
    dmmeta.pmaskfld_member pmaskfld_member:atf_amc.PmaskU32.nullable/atf_amc.PmaskU32.value
    dmmeta.pmaskfld_member pmaskfld_member:atf_amc.PmaskU32.nullable/atf_amc.PmaskU32.value2
    dmmeta.pmaskfld_member pmaskfld_member:atf_amc.PmaskU32.nullable/atf_amc.PmaskU32.value3
```

The functions for created as a result will be called `value_NullableQ`, `value_SetNullable`,
`value_Nullable_GetBit`.

The function `<field>_Set` sets the presence bit in all presence masks in which the field is a member.

It may be useful to ignore an auxiliary presence mask for the purpose of printing a struct.
Set `filter_print` to 'N' in the `pmaskfld` record if you don't want that presence
mask to omit fields when printing.

### Minimal Presence Masks
<a href="#minimal-presence-masks"></a>
A protocol message reads and sets its presence bits one at a time, through `<field>_PresentQ`
and `<field>_SetPresent`, and calls nothing else on the mask. Set `minimal:Y` in the
`pmaskfld` record to make amc emit only those accessors:

- The bitset gets `N`, `qFind`, `qGetBit`, `qSetBit` and `qClearBit` (`<field>_SetPresent`
  clears the bits of the other variants of a oneof), and `bitcurs` when a `dmmeta.fcurs`
  row asks for it, and the mask keeps `<field>_FindBit`, which maps a member field name
  to its bit.
- The bitset gets no `Nbits`, `GetBit`, `BitsEmptyQ`, `Sum1s`, `ClearBit`, `SetBit`,
  `qSetBitVal`, `qOrBitVal`, `ClearBitsAll`, `ClearBits`, `OrBits`, `ExpandBits`,
  `AllocBit` or `Sup`.
- A member field gets no `<field>_Present_GetBit`.

Every kafka2 and kapicli presence mask is minimal, and `kapi -parse` writes their rows that way.
In kafka2 the omitted functions were a third of the generated `.inl.h`.
