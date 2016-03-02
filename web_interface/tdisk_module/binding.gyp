{
	"targets": [
		{
			"target_name": "addon",

			"sources": [ "tdisk.cpp" ],

			"include_dirs": [
				"../../frontend/include"
			],

			"link_settings": {
				"libraries": [
					"-ltd-frontend"
				],
				"library_dirs": [
					"../../../frontend"
				]
			},

			"cflags!": [ "-fno-exceptions" ],
			"cflags_cc!": [ "-fno-exceptions" ]
		}
	]
}
