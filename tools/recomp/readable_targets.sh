# Used both to omit lifted definitions and to redirect references at link time.
readable_targets=(
    sub_0044D940 sub_0044DB20 sub_0044DBF0 sub_0044DFA0
    sub_00529F30 sub_0052A170 sub_0052A250 sub_0052A300
    sub_0052A330 sub_0052A4B0 sub_0052A5E0 sub_0052A630
    sub_0052A680 sub_0052A6D0 sub_0052A790 sub_0052A850
    sub_0052A920 sub_0052A9E0 sub_0052AA70 sub_0052AB10
    sub_0052AB80 sub_0052AC00 sub_0052AC80 sub_0052AD00
    sub_0052AE30 sub_0052AEA0 sub_00564240 sub_005643B0
    sub_00564410 sub_00564640 sub_00564A20 sub_00564A60
    sub_00564AA0 sub_00564B40 sub_00564CC0 sub_00564ED0
    sub_00564F40 sub_005650C0 sub_00565220 sub_00565250
    sub_00565270 sub_00565280 sub_005653F0 sub_00565530
    sub_005657C0 sub_0056AA90 sub_0056CE10 sub_0056CFA0
    sub_0056D120 sub_0056D1C0 sub_0056D250 sub_0056D330
    sub_0056D3D0 sub_0056D490 sub_0056D6D0 sub_0056D830
    sub_0056DD90 sub_0056DDD0 sub_0056DE30 sub_0056E180
    sub_0056E210 sub_0056E2F0 sub_0056E480 sub_0056E4E0
    sub_0056EFB0 sub_0056F060 sub_005720A0 sub_00572250
    sub_00572420 sub_005725B0 sub_00572850 sub_00572CE0
    sub_00572DA0 sub_00572E60
)
readable_link=("${readable_targets[@]/#/-Wl,--wrap=}")
