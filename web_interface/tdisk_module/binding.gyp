{
	"targets": [
		{
			"target_name": "addon",

			"sources": [ "tdisk.cpp" ],

			"include_dirs": [
				"../../bac/include"
			],

			"link_settings": {
				"libraries": [
					"-ltd-backend"
				],
				"library_dirs": [
					"../../../backend"
				]
			},

			"cflags!": [ "-fno-exceptions" ],
			"cflags_cc!": [ "-fno-exceptions" ]
		}
	]
}
